#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDialog>
#include <QDirIterator>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QLabel>
#include <QFile>
#include <QFileSystemModel>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMediaPlayer>
#include <QProcess>
#include <QGroupBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardPaths>
#include <QTableView>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QTreeWidget>
#include <QCoro/QCoroTimer>
#include <chrono>
#include <stdexcept>
#include <iostream>

#include <QListWidget>
#include "gui/DialogGenerateAgain.h"
#include "gui/DialogPickIntroVideo.h"
#include "gui/DialogHooks.h"
#include "gui/DialogGenerationOptions.h"
#include "gui/generation/AbstractGenerationMethodUi.h"
#include "gui/panes/PanePublishing.h"
#include "gui/panes/PaneWorkflow.h"
#include "AbstractCli.h"
#include <QRadioButton>
#include <QStackedWidget>
#include <QToolButton>
#include "CliClaude.h"
#include "CliCodex.h"
#include "gui/DialogGenerationPlan.h"
#include "gui/GenerationPlanSection.h"
#include "gui/MainWindow.h"
#include "gui/panes/PaneGeneration.h"
#include "gui/panes/PaneInspiration.h"
#include "gui/panes/PaneProducts.h"
#include "gui/panes/PaneProperties.h"
#include "gui/panes/PaneSettings.h"
#include "gui/panes/PaneStatistics.h"
#include "AvailableCliTable.h"
#include "model/FavoriteHooks.h"
#include "model/FavoriteVideoPrompts.h"
#include "model/PreferredHashtags.h"
#include "model/PromptLessons.h"
#include "model/SavedPrompts.h"
#include "model/TableProjects.h"
#include "model/TableAccounts.h"
#include "model/accounts/AbstractSocialAccount.h"
#include "model/imagegen/ImageGeneratorCli.h"
#include "model/videogen/VideoGenerationWorkflow.h"
#include "model/properties/TreeProperties.h"
#include "model/videos/SocialStatistics.h"
#include "model/videos/CreativeCaptionService.h"
#include "model/videos/TableVideoStatistics.h"
#include "model/videogen/AbstractGenerationMethod.h"
#include "model/videogen/AbstractVideoGenerator.h"
#include "model/videogen/TableGenerationSettings.h"
#include "model/videogen/VideoGenerationRecipe.h"
#include "model/videogen/VideoClipProcessing.h"
#include "model/videogen/VideoGeneratorGemini.h"
#include "model/videogen/VideoGeneratorGoogleFlow.h"
#include "model/videogen/VideoGeneratorRouter.h"
#include "model/videogen/AbstractMultiVideoWorkflow.h"
#include "model/videogen/ProductShowcaseMultiVideoWorkflow.h"
#include "model/videogen/UpgradeOverlayComposer.h"
#include "model/research/ProductSource.h"
#include "model/research/ProductVideoIndex.h"
#include "model/research/ResearchStore.h"
#include "model/storytelling/StoryDevelopment.h"
#include "model/storytelling/DramaDirection.h"
#include "model/storytelling/StoryPlanner.h"
#include "model/storytelling/StoryProductionWorkflow.h"
#include "model/storytelling/StorySchemas.h"
#include "gui/MultiVideoStepWidget.h"
#include "gui/DialogMultiVideoGeneration.h"
#include "gui/ProductFilterWidget.h"
#include "gui/ProductTypeSelector.h"
#include "gui/WidgetStoryStudio.h"
#include "../common/workingdirectory/WorkingDirectoryManager.h"

static void require(bool condition, const char *message)
{
    if (!condition) throw std::runtime_error(message);
}

static void writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    require(file.open(QIODevice::WriteOnly), "open fixture file");
    require(file.write(data) == data.size(), "write fixture file");
}

static QByteArray readFile(const QString &path)
{
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), "read fixture file");
    return file.readAll();
}

class FakeGenerator : public AbstractVideoGenerator
{
public:
    mutable QList<VideoGenerationRecipe> calls;
    mutable QStringList outputs;
    mutable bool fail = false;
    mutable int browserFailures = 0;
    mutable int rejectionFailures = 0;
    mutable std::function<void()> onCall;
    QString getId() const override { return QStringLiteral("test-backend"); }
    QString getName() const override { return QStringLiteral("Test backend"); }
    QCoro::Task<Result> generate(const QString &prompt, const QStringList &images,
                                const QString &output, const QVariantMap &settings) const override
    {
        VideoGenerationRecipe recipe{getId(), prompt, images, settings};
        calls << recipe;
        outputs << output;
        if (onCall) onCall();
        co_await QCoro::sleepFor(std::chrono::milliseconds(20));
        Result result;
        if (browserFailures > 0)
        {
            --browserFailures;
            result.errorMessage = QStringLiteral("Browser connection lost");
            result.browserLost = true;
            co_return result;
        }
        if (rejectionFailures > 0)
        {
            --rejectionFailures;
            result.errorMessage = QStringLiteral("Gemini returned text without a video");
            result.rejected = true;
            co_return result;
        }
        if (fail)
        {
            result.errorMessage = QStringLiteral("Test failure");
            co_return result;
        }
        require(recipe.save(QDir(output), &result.errorMessage), "save fake recipe");
        writeFile(QDir(output).filePath("generation_prompt.txt"), prompt.toUtf8());
        result.videoPath = QDir(output).filePath("take.mp4");
        writeFile(result.videoPath, "fake video; never contact a real provider");
        co_return result;
    }
};

static void checkRecipes(const QDir &root)
{
    const QString source = root.filePath("source.png");
    writeFile(source, "original source");
    root.mkpath("saved");
    VideoGenerationRecipe recipe{"test-backend", "Initial prompt", {source}, {{"quality", 7}}};
    QString error;
    require(recipe.save(QDir(root.filePath("saved")), &error), "save recipe");
    writeFile(root.filePath("saved/generation_prompt.txt"),
              "Known pitfalls from past generations — do NOT repeat these:\n"
              "- Keep shoe straps consistent across frames.\n\n"
              "Actual successful prompt");
    require(QDir().rename(root.filePath("saved"), root.filePath("moved")), "move generation");
    VideoGenerationRecipe loaded;
    require(VideoGenerationRecipe::load(QDir(root.filePath("moved")), &loaded, &error), "load moved recipe");
    require(loaded.prompt == "Actual successful prompt", "prefer actual successful prompt and strip legacy pitfalls");
    require(loaded.settings == recipe.settings, "preserve settings");
    require(readFile(loaded.imagePaths.first()) == "original source", "portable source copy");
    QFile::remove(loaded.imagePaths.first());
    require(!VideoGenerationRecipe::load(QDir(root.filePath("moved")), &loaded, &error), "reject missing image");
    writeFile(root.filePath("moved/generation_config.json"), "broken JSON");
    require(!VideoGenerationRecipe::load(QDir(root.filePath("moved")), &loaded, &error), "reject broken recipe");
}

static void checkPlan(SavedPrompts &saved)
{
    DialogGenerationPlan noCli{{}, {}, &saved, "vertical (9:16)"};
    const auto clis = AbstractCli::ALL_CLIS(); // capabilities only; no CLI is executed
    DialogGenerationPlan dialog{{}, clis, &saved, "vertical (9:16)"};
    for (auto *group : dialog.findChildren<QGroupBox *>())
    {
        auto *section = dynamic_cast<GenerationPlanSection *>(group);
        if (!section) continue;
        const bool selected = !section->title().contains("Gemini")
            && !section->title().contains("Google Flow")
            && !section->title().contains("Grok");
        section->setChecked(selected);
        section->setGenerationCount(section->title().startsWith("One") ? 3
            : section->title().startsWith("Several") ? 2 : 4);
        for (auto *editor : section->findChildren<QPlainTextEdit *>()) editor->setPlainText("Test prompt");
        require(section->findChild<QSpinBox *>("spinCount")->isEnabled() == selected,
                "count follows content checkbox");
    }
    auto plan = dialog.plan();
    require(plan.oneImage && plan.imageCount == 3, "image count");
    require(plan.slideshow && plan.slideshowCount == 2, "slideshow count");
    require(plan.videos.size() == 1 && plan.videos.first().count == 4, "checked video count");
    dialog.accept();
    DialogGenerationPlan restored{{}, clis, &saved, "vertical (9:16)"};
    require(restored.plan().imageCount == 3 && restored.plan().slideshowCount == 2
            && restored.plan().videos.first().count == 4, "remember generation counts");
}

static void checkMultiVideoPromptManagement(SavedPrompts &saved)
{
    const auto clis = AbstractCli::ALL_CLIS();
    saved.savePrompt(QStringLiteral("Fashion Hook 1"), QStringLiteral("Dynamic zoom on high heel shoes"));
    saved.savePrompt(QStringLiteral("Product Spin"), QStringLiteral("360 degree turntable rotation in studio lighting"));

    DialogMultiVideoGeneration dialog{clis, &saved, nullptr};
    require(dialog.savedIntroPromptCombo() != nullptr, "intro prompt combo exists");
    require(dialog.savedAfterIntroPromptCombo() != nullptr, "after-intro prompt combo exists");
    require(dialog.savedIntroPromptCombo()->count() >= 2, "saved prompts loaded into intro combo");
    require(dialog.savedAfterIntroPromptCombo()->count() >= 2, "saved prompts loaded into after-intro combo");

    // Load a prompt into intro
    dialog.savedIntroPromptCombo()->setCurrentText(QStringLiteral("Fashion Hook 1"));
    dialog.loadIntroPromptButton()->click();
    require(dialog.introPrompt() == QStringLiteral("Dynamic zoom on high heel shoes"), "load intro prompt from saved");

    // Load another prompt into after-intro
    dialog.savedAfterIntroPromptCombo()->setCurrentText(QStringLiteral("Product Spin"));
    dialog.loadAfterIntroPromptButton()->click();
    require(dialog.afterIntroPrompt() == QStringLiteral("360 degree turntable rotation in studio lighting"), "load after-intro prompt from saved");

    // Test setting prompts
    dialog.setIntroPrompt(QStringLiteral("Custom unique hook prompt"));
    require(dialog.introPrompt() == QStringLiteral("Custom unique hook prompt"), "setIntroPrompt works");

    dialog.setAfterIntroPrompt(QStringLiteral("Custom unique showcase prompt"));
    require(dialog.afterIntroPrompt() == QStringLiteral("Custom unique showcase prompt"), "setAfterIntroPrompt works");
}

static void checkMultiVideoPropertySelection(TreeProperties &properties, TableVideos &videos, SavedPrompts &saved)
{
    const auto clis = AbstractCli::ALL_CLIS();

    // Add properties and values to properties catalog
    const QModelIndex prop1 = properties.addProperty(QStringLiteral("MultiVideo Background"));
    const QModelIndex val1_1 = properties.addValue(prop1, QStringLiteral("Warm modern living room"),
                                                   QStringLiteral("in a warm modern living room"));
    const QModelIndex val1_2 = properties.addValue(prop1, QStringLiteral("Sunny Street"),
                                                   QStringLiteral("on a sunny city street"));

    const QModelIndex prop2 = properties.addProperty(QStringLiteral("MultiVideo Lighting"));
    const QModelIndex val2_1 = properties.addValue(prop2, QStringLiteral("Studio High-Key"),
                                                   QStringLiteral("with dramatic high-key studio lighting"));

    DialogMultiVideoGeneration dialog{clis, &saved, &properties, &videos, nullptr};

    require(!dialog.introPropertyRows().isEmpty(), "intro property rows populated from TreeProperties");
    require(dialog.introPropertyRows().size() >= 2, "at least 2 property rows present");
    require(dialog.introFinalPreviewLabel() != nullptr, "final preview label exists");

    // Base prompt
    dialog.setIntroPrompt(QStringLiteral("Dynamic zoom on high heel shoes"));
    dialog.setAfterIntroPrompt(QStringLiteral("360 degree turntable rotation"));

    // Both properties checked by default
    require(dialog.introPropertyRows()[0].checkBox->isChecked(), "property 1 checked by default");
    require(dialog.introPropertyRows()[1].checkBox->isChecked(), "property 2 checked by default");

    QString introPrompt = dialog.introPrompt();
    require(introPrompt.contains(QStringLiteral("Dynamic zoom on high heel shoes.")), "introPrompt starts with base prompt");
    require(introPrompt.contains(dialog.introPropertyRows()[0].valueCombo->currentData(Qt::UserRole + 1).toString()), "introPrompt contains property 1 fragment");
    require(introPrompt.contains(dialog.introPropertyRows()[1].valueCombo->currentData(Qt::UserRole + 1).toString()), "introPrompt contains property 2 fragment");

    // Live preview label should match introPrompt()
    require(dialog.introFinalPreviewLabel()->text() == introPrompt, "live preview label matches computed intro prompt");

    // After-intro prompt should NOT contain any property fragments
    require(dialog.afterIntroPrompt() == QStringLiteral("360 degree turntable rotation"), "after-intro prompt has no property fragments");

    // Raw prompt should return base text only
    require(dialog.rawIntroPrompt() == QStringLiteral("Dynamic zoom on high heel shoes"), "rawIntroPrompt returns base text");

    // Uncheck property 2: prompt should no longer contain property 2 fragment
    dialog.introPropertyRows()[1].checkBox->setChecked(false);
    require(!dialog.introPropertyRows()[1].valueCombo->isEnabled(), "unchecking disables combo box");
    require(!dialog.introPrompt().contains(dialog.introPropertyRows()[1].valueCombo->currentData(Qt::UserRole + 1).toString()), "introPrompt excludes unchecked property fragment");
    require(dialog.introFinalPreviewLabel()->text() == dialog.introPrompt(), "live preview label updates when property unchecked");

    // Change property 1 value in combo
    auto &row0 = dialog.introPropertyRows()[0];
    const int newIndex = (row0.valueCombo->currentIndex() == 0) ? 1 : 0;
    row0.valueCombo->setCurrentIndex(newIndex);
    const QString newFragment = row0.valueCombo->itemData(newIndex, Qt::UserRole + 1).toString();
    require(dialog.introPrompt().contains(newFragment), "introPrompt contains newly selected property fragment");

    // introPropertyValueIds() should contain checked property value UUID
    const QList<QUuid> valueIds = dialog.introPropertyValueIds();
    require(valueIds.contains(row0.valueCombo->currentData(Qt::UserRole).toUuid()), "introPropertyValueIds contains selected property 1 value UUID");
    require(!valueIds.contains(dialog.introPropertyRows()[1].valueCombo->currentData(Qt::UserRole).toUuid()), "introPropertyValueIds does NOT contain unchecked property 2 value UUID");

    // Uncheck ALL properties: introPrompt() returns exact base prompt
    dialog.introPropertyRows()[0].checkBox->setChecked(false);
    require(dialog.introPrompt() == QStringLiteral("Dynamic zoom on high heel shoes"), "all properties unchecked returns exact base prompt");
}

static void waitForBatch(PaneGeneration &pane)
{
    QElapsedTimer timer;
    timer.start();
    while (!pane.isEnabled() && timer.elapsed() < 5000)
    {
        QApplication::processEvents();
        QThread::msleep(2);
    }
    require(pane.isEnabled(), "batch completed within timeout");
    QApplication::processEvents();
}

static void answerRepeatDialog(int count, bool accept = true, const QString &extraPrompt = QString())
{
    QTimer::singleShot(0, [count, accept, extraPrompt]() {
        bool found = false;
        for (auto *widget : QApplication::topLevelWidgets())
        {
            if (auto *dialog = dynamic_cast<DialogGenerateAgain *>(widget))
            {
                dialog->findChild<QSpinBox *>("spinCount")->setValue(count);
                if (!extraPrompt.isNull())
                {
                    dialog->setExtraPrompt(extraPrompt);
                }
                if (accept) dialog->accept(); else dialog->reject();
                found = true;
            }
        }
        require(found, "repeat dialog opened");
    });
}

static void checkExtraPromptPhrase()
{
    // Empty or whitespace
    require(PaneGeneration::appendExtraPromptPhrase(QStringLiteral("A cute puppy"), QString())
            == QStringLiteral("A cute puppy"), "empty extra prompt returns base");
    require(PaneGeneration::appendExtraPromptPhrase(QStringLiteral("A cute puppy"), QStringLiteral("   "))
            == QStringLiteral("A cute puppy"), "whitespace extra prompt returns base");
    require(PaneGeneration::appendExtraPromptPhrase(QStringLiteral("A cute puppy. Video format: vertical (9:16)."), QStringLiteral("  "))
            == QStringLiteral("A cute puppy. Video format: vertical (9:16)."), "whitespace with format returns base");

    // Plain prompt without format suffix
    require(PaneGeneration::appendExtraPromptPhrase(QStringLiteral("A cute puppy"), QStringLiteral("wearing sunglasses"))
            == QStringLiteral("A cute puppy. wearing sunglasses."), "appends with periods");
    require(PaneGeneration::appendExtraPromptPhrase(QStringLiteral("A cute puppy."), QStringLiteral("wearing sunglasses."))
            == QStringLiteral("A cute puppy. wearing sunglasses."), "avoids double periods");
    require(PaneGeneration::appendExtraPromptPhrase(QStringLiteral("A cute puppy!"), QStringLiteral("wearing sunglasses"))
            == QStringLiteral("A cute puppy! wearing sunglasses."), "preserves existing terminal exclamation");

    // Prompt with format suffix
    require(PaneGeneration::appendExtraPromptPhrase(QStringLiteral("A cute puppy. Video format: vertical (9:16)."), QStringLiteral("wearing sunglasses"))
            == QStringLiteral("A cute puppy. wearing sunglasses. Video format: vertical (9:16)."), "inserts before format suffix");
    require(PaneGeneration::appendExtraPromptPhrase(QStringLiteral("A cute puppy Video format: vertical (9:16)."), QStringLiteral("wearing sunglasses."))
            == QStringLiteral("A cute puppy. wearing sunglasses. Video format: vertical (9:16)."), "inserts cleanly when base lacks period before format suffix");

    // DialogGenerateAgain extra prompt + Recorder-backed video generator selector
    DialogGenerateAgain repeatDlg(QStringLiteral("Test configuration"), QStringLiteral("google-flow-browser"));
    require(repeatDlg.extraPrompt().isEmpty(), "DialogGenerateAgain default extraPrompt is empty");
    repeatDlg.setExtraPrompt(QStringLiteral("warm sunset lighting"));
    require(repeatDlg.extraPrompt() == QStringLiteral("warm sunset lighting"), "DialogGenerateAgain setExtraPrompt");
    require(repeatDlg.videoGeneratorId() == QStringLiteral("google-flow-browser"),
            "DialogGenerateAgain preselects requested registered video generator");
    repeatDlg.setVideoGeneratorId(QStringLiteral("gemini-browser"));
    require(repeatDlg.videoGeneratorId() == QStringLiteral("gemini-browser"),
            "DialogGenerateAgain allows switching between registered video generators");

    // DialogPickIntroVideo extra prompt
    AbstractMultiVideoWorkflow::TakeInfo sampleTake;
    sampleTake.stepIndex = 0;
    sampleTake.takeIndex = 0;
    sampleTake.expectedFileName = QStringLiteral("take_1.mp4");
    sampleTake.completed = true;
    DialogPickIntroVideo pickDlg(0, QStringLiteral("Intro"), {sampleTake}, 0, nullptr);
    require(pickDlg.extraPrompt().isEmpty(), "DialogPickIntroVideo default extraPrompt is empty");
    require(pickDlg.extraPromptEdit() != nullptr, "DialogPickIntroVideo extraPromptEdit is accessible");
    pickDlg.extraPromptEdit()->setText(QStringLiteral("cinematic slow motion"));
    emit pickDlg.extraPromptEdit()->returnPressed();
    require(pickDlg.isRegenerateRequested(), "returnPressed on lineEditExtraPrompt triggers regenerate");
    require(pickDlg.extraPrompt() == QStringLiteral("cinematic slow motion"), "DialogPickIntroVideo captured extra prompt on returnPressed");
}

static void checkDialogHooksPickQuote(const QDir &root)
{
    FavoriteHooks hooks(root.path());
    hooks.setHooks({QStringLiteral("The heel that owns the room."), QStringLiteral("Step into power.")});

    DialogHooks::Context context;
    context.favoriteHooks = hooks.hooks();
    context.preferredHashtags = {QStringLiteral("#fallbackTag")};
    context.codeTag = QStringLiteral("#qs0001");

    QList<QPair<QString, QString>> existingHooks;
    existingHooks.append(qMakePair(
        QStringLiteral("First Hook"),
        QStringLiteral("Stunning heels for your night out! #shoes #fashion #qs0001")));

    DialogHooks dlg(existingHooks, context);

    auto *btnPick = dlg.findChild<QPushButton *>("buttonPickQuote");
    require(btnPick != nullptr, "buttonPickQuote exists in DialogHooks");
    require(btnPick->text() == QStringLiteral("Pick quote"), "buttonPickQuote text is 'Pick quote'");

    // 1. Simulate clicking "Pick quote" and accepting DialogPickQuote with first item
    QTimer::singleShot(50, []() {
        for (QWidget *widget : QApplication::topLevelWidgets())
        {
            if (auto *picker = qobject_cast<QDialog *>(widget))
            {
                if (picker->windowTitle() == QStringLiteral("Pick Quote"))
                {
                    auto *list = picker->findChild<QListWidget *>();
                    if (list && list->count() > 0)
                    {
                        list->setCurrentRow(0); // "The heel that owns the room."
                        picker->accept();
                        return;
                    }
                }
            }
        }
    });

    btnPick->click();

    require(dlg.allHooks().size() == 2, "hook row added after picking quote");
    require(dlg.allHooks()[1].first == QStringLiteral("The heel that owns the room."),
            "new row hook column matches picked quote");
    require(dlg.allHooks()[1].second == QStringLiteral("The heel that owns the room. #shoes #fashion #qs0001"),
            "new row description column has quote + hashtags of first line");
    require(dlg.selectedHook() == QStringLiteral("The heel that owns the room."),
            "selectedHook reflects picked quote");
    require(dlg.selectedDescription() == QStringLiteral("The heel that owns the room. #shoes #fashion #qs0001"),
            "selectedDescription reflects picked quote with first line hashtags");

    // 2. Test empty initial table: uses fallback hashtags and code tag
    DialogHooks dlgEmpty({}, context);
    auto *btnPickEmpty = dlgEmpty.findChild<QPushButton *>("buttonPickQuote");
    require(btnPickEmpty != nullptr, "buttonPickQuote exists on empty dialog");

    QTimer::singleShot(50, []() {
        for (QWidget *widget : QApplication::topLevelWidgets())
        {
            if (auto *picker = qobject_cast<QDialog *>(widget))
            {
                if (picker->windowTitle() == QStringLiteral("Pick Quote"))
                {
                    auto *list = picker->findChild<QListWidget *>();
                    if (list && list->count() > 1)
                    {
                        list->setCurrentRow(1); // "Step into power."
                        picker->accept();
                        return;
                    }
                }
            }
        }
    });

    btnPickEmpty->click();

    require(dlgEmpty.allHooks().size() == 1, "hook row added to empty dialog");
    require(dlgEmpty.allHooks()[0].first == QStringLiteral("Step into power."),
            "hook column matches second picked quote");
    require(dlgEmpty.allHooks()[0].second == QStringLiteral("Step into power. #fallbackTag #qs0001"),
            "description column has quote + fallback hashtags + code tag");

    // 3. Test search filter in DialogPickQuote
    DialogHooks dlgFilter({}, context);
    auto *btnPickFilter = dlgFilter.findChild<QPushButton *>("buttonPickQuote");
    QTimer::singleShot(50, []() {
        for (QWidget *widget : QApplication::topLevelWidgets())
        {
            if (auto *picker = qobject_cast<QDialog *>(widget))
            {
                if (picker->windowTitle() == QStringLiteral("Pick Quote"))
                {
                    auto *edit = picker->findChild<QLineEdit *>();
                    auto *list = picker->findChild<QListWidget *>();
                    if (edit && list)
                    {
                        edit->setText(QStringLiteral("power"));
                        require(list->item(0)->isHidden(), "item 0 filtered out");
                        require(!list->item(1)->isHidden(), "item 1 matches filter");
                        picker->accept();
                        return;
                    }
                }
            }
        }
    });

    btnPickFilter->click();

    require(dlgFilter.allHooks().size() == 1, "hook row added after filter");
    require(dlgFilter.allHooks()[0].first == QStringLiteral("Step into power."),
            "filtered quote was picked");

    // 4. Test new code tag format without '#' (e.g. "qs0001") and max 5 hashtags
    {
        DialogHooks::Context contextNoHash = context;
        contextNoHash.codeTag = QStringLiteral("qs0001");

        QList<QPair<QString, QString>> legacyHooks;
        // First description has 6 hashtags + legacy #qs0001
        legacyHooks.append(qMakePair(
            QStringLiteral("First Hook"),
            QStringLiteral("Awesome outfit! #tag1 #tag2 #tag3 #tag4 #tag5 #tag6 #qs0001")));

        DialogHooks dlgNoHash(legacyHooks, contextNoHash);
        auto *btnPickNoHash = dlgNoHash.findChild<QPushButton *>("buttonPickQuote");
        require(btnPickNoHash != nullptr, "buttonPickQuote exists");

        QTimer::singleShot(50, []() {
            for (QWidget *widget : QApplication::topLevelWidgets())
            {
                if (auto *picker = qobject_cast<QDialog *>(widget))
                {
                    if (picker->windowTitle() == QStringLiteral("Pick Quote"))
                    {
                        auto *list = picker->findChild<QListWidget *>();
                        if (list && list->count() > 0)
                        {
                            list->setCurrentRow(0); // "The heel that owns the room."
                            picker->accept();
                            return;
                        }
                    }
                }
            }
        });

        btnPickNoHash->click();

        require(dlgNoHash.allHooks().size() == 2, "hook row added");
        // Verify: capped to 5 hashtags (#tag1..#tag5), #qs0001 stripped as code tag, qs0001 appended without '#'
        require(dlgNoHash.allHooks()[1].second == QStringLiteral("The heel that owns the room. #tag1 #tag2 #tag3 #tag4 #tag5 qs0001"),
                "new row description capped to 5 hashtags and uses qs0001 without '#'");
    }
}

static void checkMultiVideo(const QDir &root)
{
    // 1. Workflow setup and step structure
    ProductShowcaseMultiVideoWorkflow workflow;
    const QString introPrompt = QStringLiteral("Bold opening zoom on product line");
    const QString afterIntroPrompt = QStringLiteral("Sleek 360 rotation with details");

    // Up to 4 images per step
    QList<QList<AbstractMultiVideoWorkflow::ImageInput>> stepImages;
    // Step 0 (Intro): 3 images
    stepImages.append({
        {root.filePath("img_intro_1.png"), AbstractMultiVideoWorkflow::ImageRegenOption::KeepOriginal, ""},
        {root.filePath("img_intro_2.png"), AbstractMultiVideoWorkflow::ImageRegenOption::Regenerate, ""},
        {root.filePath("img_intro_3.png"), AbstractMultiVideoWorkflow::ImageRegenOption::IsolateOnWhite, ""}
    });
    // Step 1 (Product 1): 4 images
    stepImages.append({
        {root.filePath("prod1_1.png"), AbstractMultiVideoWorkflow::ImageRegenOption::KeepOriginal, ""},
        {root.filePath("prod1_2.png"), AbstractMultiVideoWorkflow::ImageRegenOption::Regenerate, ""},
        {root.filePath("prod1_3.png"), AbstractMultiVideoWorkflow::ImageRegenOption::IsolateOnWhite, ""},
        {root.filePath("prod1_4.png"), AbstractMultiVideoWorkflow::ImageRegenOption::KeepOriginal, ""}
    });
    // Step 2 (Product 2): 4 images
    stepImages.append({
        {root.filePath("prod2_1.png"), AbstractMultiVideoWorkflow::ImageRegenOption::KeepOriginal, ""},
        {root.filePath("prod2_2.png"), AbstractMultiVideoWorkflow::ImageRegenOption::KeepOriginal, ""},
        {root.filePath("prod2_3.png"), AbstractMultiVideoWorkflow::ImageRegenOption::Regenerate, ""},
        {root.filePath("prod2_4.png"), AbstractMultiVideoWorkflow::ImageRegenOption::IsolateOnWhite, ""}
    });

    // 1 intro step + 2 product steps = 3 steps total
    // Intro: 2 takes, Product steps: 3 takes each -> Total: 2 + 3 + 3 = 8 takes
    workflow.configure(3, introPrompt, 2, afterIntroPrompt, 3, stepImages);

    require(workflow.steps().size() == 3, "3 steps configured");
    require(workflow.steps()[0].type == AbstractMultiVideoWorkflow::StepType::Intro, "step 0 is intro");
    require(workflow.steps()[1].type == AbstractMultiVideoWorkflow::StepType::AfterIntro, "step 1 is after-intro");
    require(workflow.steps()[2].type == AbstractMultiVideoWorkflow::StepType::AfterIntro, "step 2 is after-intro");
    require(workflow.steps()[0].images.size() == 3, "intro has 3 images");
    require(workflow.steps()[1].images.size() == 4, "step 1 has 4 images");
    require(workflow.steps()[2].images.size() == 4, "step 2 has 4 images");
    require(workflow.totalVideoCount() == 8, "total 8 videos expected (2 intro + 2*3 after-intro)");
    require(workflow.completedVideoCount() == 0, "0 completed initially");

    // 2. File naming conventions for Dropbox upload / sorting
    require(workflow.videoFileName(0, 0) == QStringLiteral("01_step1_intro_take01.mp4"), "take 0 name");
    require(workflow.videoFileName(0, 1) == QStringLiteral("01_step1_intro_take02.mp4"), "take 1 name");
    require(workflow.videoFileName(1, 0) == QStringLiteral("02_step2_product1_take01.mp4"), "step 2 take 1 name");
    require(workflow.videoFileName(1, 2) == QStringLiteral("02_step2_product1_take03.mp4"), "step 2 take 3 name");
    require(workflow.videoFileName(2, 0) == QStringLiteral("03_step3_product2_take01.mp4"), "step 3 take 1 name");

    // 3. Serialization and state persistence (manifest)
    const QString manifestFile = root.filePath("multi_video_workflow.json");
    require(workflow.saveToFile(manifestFile), "save multi-video manifest");

    ProductShowcaseMultiVideoWorkflow restored;
    require(restored.loadFromFile(manifestFile), "load multi-video manifest");
    require(restored.totalVideoCount() == 8, "restored total video count");
    require(restored.steps().size() == 3, "restored steps size");
    require(restored.steps()[0].prompt == introPrompt, "restored intro prompt");
    require(restored.steps()[1].prompt == afterIntroPrompt, "restored after-intro prompt");

    // 4. Partial completion & Resume check:
    // Suppose 4 out of 8 videos were generated and blocked by quota limit
    restored.setConversationUrl(QStringLiteral("https://gemini.google.com/app/test_conv_1234"));
    for (int i = 0; i < 4; ++i)
    {
        restored.takes()[i].completed = true;
        restored.takes()[i].filePath = root.filePath(restored.takes()[i].expectedFileName);
    }
    require(restored.completedVideoCount() == 4, "4 of 8 completed");
    require(restored.saveToFile(manifestFile), "save partially completed manifest");

    ProductShowcaseMultiVideoWorkflow resumed;
    require(resumed.loadFromFile(manifestFile), "load partially completed manifest");
    require(resumed.completedVideoCount() == 4, "resumed sees 4 completed");
    require(resumed.totalVideoCount() == 8, "resumed sees total 8");
    require(!resumed.takes()[4].completed, "take 4 is ready to be resumed");
    require(resumed.conversationUrl() == QStringLiteral("https://gemini.google.com/app/test_conv_1234"),
            "conversationUrl persisted across resume");

    // 5. TableProjects multi-video support
    TableProjects projects{root.path()};
    const int singleRow = projects.addProject(root.filePath("source.png"), "", "Single Bag", "Best bag");
    require(!projects.isMultiVideoProject(singleRow), "standard project is not multi-video");
    require(projects.projectType(singleRow) == QStringLiteral("single"), "standard project type is single");

    const int multiRow = projects.addMultiVideoProject("Multi Bag Showcase", root.filePath("source.png"));
    require(projects.isMultiVideoProject(multiRow), "multi-video project detected");
    require(projects.projectType(multiRow) == QStringLiteral("multi_video"), "multi-video project type");
    require(projects.data(projects.index(singleRow, TableProjects::IND_TYPE), Qt::DisplayRole).toString()
            == QStringLiteral("Single"), "standard project displays 'Single'");
    require(projects.data(projects.index(multiRow, TableProjects::IND_TYPE), Qt::DisplayRole).toString()
            == QStringLiteral("Multi-video"), "multi-video project displays 'Multi-video'");
    require(TableProjects::formatTypeLabel(QStringLiteral("custom_kind")) == QStringLiteral("Custom-kind"),
            "future project kind formatted properly");

    // 6. Settings for CLI validation frame count (5 to 10)
    TableGenerationSettings genSettings{root.path()};
    const auto geminiSettings = genSettings.settingsFor(QStringLiteral("gemini-browser"));
    require(geminiSettings.contains(QStringLiteral("validationFramesCount")),
            "validationFramesCount setting present");
    const int frameCount = geminiSettings.value(QStringLiteral("validationFramesCount")).toInt();
    require(frameCount >= 5 && frameCount <= 10, "validationFramesCount in range 5-10");

    // 7. MultiVideoStepWidget unit check
    MultiVideoStepWidget stepWidget{0, true};
    require(stepWidget.isIntro(), "step widget is intro");
    stepWidget.setImage(0, root.filePath("source.png"), AbstractMultiVideoWorkflow::ImageRegenOption::Regenerate);
    require(stepWidget.imageInputs().size() == 1, "1 image set on widget");
    require(stepWidget.imageInputs()[0].regenOption == AbstractMultiVideoWorkflow::ImageRegenOption::Regenerate,
            "regen option correctly stored");
}

static void checkRegeneratedStepOrder(const QDir &root)
{
    for (const bool replace : {false, true})
    {
        ProductShowcaseMultiVideoWorkflow workflow;
        workflow.configure(3, "Intro", 1, "Show attached products", 1);
        workflow.takes()[0].completed = true;
        workflow.takes()[1].completed = true;
        workflow.setSelectedTakeIndex(0, 0);
        workflow.regenerateStep(1, 2, replace);
        const auto &takes = workflow.takes();
        require(takes.last().stepIndex == 2, "step 2 regeneration precedes unfinished step 3");
        require(takes[1].stepIndex == 1 && takes[1].takeIndex == 0, "step 2 take IDs preserved");
        require(takes[2].stepIndex == 1 && takes[2].takeIndex == 1 && !takes[2].completed,
                "new step 2 take ready before step 3");
        require(takes[1].completed == !replace, "append preserves old take; replacement resets it");

        // Reproduce the old on-disk order: regenerated step 2 takes appended
        // after step 3. Loading must repair execution order without renaming.
        auto legacy = workflow.toJson();
        auto legacyTakes = legacy["takes"].toArray();
        legacyTakes.insert(1, legacyTakes.takeAt(legacyTakes.size() - 1));
        legacy["takes"] = legacyTakes;
        ProductShowcaseMultiVideoWorkflow restored;
        require(restored.fromJson(legacy), "load legacy regeneration queue");
        require(restored.takes().last().stepIndex == 2, "legacy queue restored in step order");
        require(restored.takes()[2].expectedFileName == workflow.videoFileName(1, 1),
                "legacy take filenames preserved");
        const QString manifest = root.filePath("regeneration_order.json");
        require(restored.saveToFile(manifest), "save repaired regeneration queue");
        ProductShowcaseMultiVideoWorkflow reloaded;
        require(reloaded.loadFromFile(manifest), "reload repaired regeneration queue");
        require(reloaded.takes().last().stepIndex == 2, "step order survives save and reload");

        int startedStep = -1;
        QObject::connect(&reloaded, &AbstractMultiVideoWorkflow::takeStarted, &reloaded,
                         [&](int stepIndex, int, const QString &) {
            startedStep = stepIndex;
            reloaded.cancel(); // Check scheduling without contacting a provider.
        });
        QTemporaryDir output;
        require(output.isValid(), "temporary regeneration output");
        reloaded.start(output.path(), output.path(), "test-backend", {}, nullptr, nullptr, {});
        QElapsedTimer timer;
        timer.start();
        while (reloaded.state() == AbstractMultiVideoWorkflow::State::Running && timer.elapsed() < 2000)
        {
            QApplication::processEvents();
            QThread::msleep(5);
        }
        require(startedStep == 1, "resume actually starts regenerated step 2 before step 3");
        require(reloaded.state() == AbstractMultiVideoWorkflow::State::Cancelled,
                "scheduling check stops before generation");
    }
}

static void checkStepSelectionGates()
{
    for (const int count : {1, 2})
    {
        QTemporaryDir output;
        require(output.isValid(), "temporary step selection output");
        ProductShowcaseMultiVideoWorkflow workflow;
        workflow.configure(3, "Intro", 1, "Products", count);
        for (auto &take : workflow.takes())
        {
            take.completed = take.stepIndex < 2;
            take.conversationUrl = QStringLiteral("https://gemini.google.com/app/step%1_take%2")
                .arg(take.stepIndex).arg(take.takeIndex);
        }

        int requestedStep = -1;
        int startedStep = -1;
        QObject::connect(&workflow, &AbstractMultiVideoWorkflow::takeStarted, &workflow,
                         [&](int step, int, const QString &) { startedStep = step; });
        QObject::connect(&workflow, &AbstractMultiVideoWorkflow::introSelectionRequested, &workflow,
                         [&](const auto &takes) {
            require(takes.size() == 1, "single intro still requires approval");
            requestedStep = 0;
        });
        QObject::connect(&workflow, &AbstractMultiVideoWorkflow::takeSelectionRequested, &workflow,
                         [&](int step, const auto &takes) {
            require(takes.size() == count, "picker contains current step takes");
            requestedStep = step;
        });
        workflow.start(output.path(), output.path(), "test-backend", {}, nullptr, nullptr, {});
        QApplication::processEvents();
        require(workflow.state() == AbstractMultiVideoWorkflow::State::Paused && requestedStep == 0,
                "resume gates an unselected intro even with later takes already saved");
        require(startedStep == -1, "no next step starts before intro approval");

        workflow.selectIntroTake(0);
        QApplication::processEvents();
        require(workflow.state() == AbstractMultiVideoWorkflow::State::Paused && requestedStep == 1,
                "step 2 must be approved before step 3, for single and multiple takes");
        require(startedStep == -1, "step 3 stays blocked while step 2 picker is open");
        requestedStep = -1;
        workflow.resume(); // Equivalent to dismissing the picker and resuming later.
        QApplication::processEvents();
        require(requestedStep == 1 && startedStep == -1, "resume cannot bypass step 2 selection");
        workflow.selectTake(1, 999);
        require(workflow.state() == AbstractMultiVideoWorkflow::State::Paused,
                "invalid take cannot release the selection gate");

        ProductShowcaseMultiVideoWorkflow restored;
        require(restored.loadFromFile(QDir(output.path()).filePath("multi_video_workflow.json")),
                "reload project waiting for step 2 selection");
        requestedStep = -1;
        QObject::connect(&restored, &AbstractMultiVideoWorkflow::takeSelectionRequested, &restored,
                         [&](int step, const auto &) { requestedStep = step; });
        QObject::connect(&restored, &AbstractMultiVideoWorkflow::takeStarted, &restored,
                         [&](int step, int, const QString &) {
            startedStep = step;
            restored.cancel(); // Observe scheduling without contacting a provider.
        });
        restored.start(output.path(), output.path(), "test-backend", {}, nullptr, nullptr, {});
        QApplication::processEvents();
        require(requestedStep == 1 && startedStep == -1, "saved selection gate survives restart");
        restored.selectTake(1, count - 1);
        QApplication::processEvents();
        require(startedStep == 2, "choosing step 2 releases step 3 generation");
        require(restored.selectedTakeIndex(1) == count - 1, "chosen step 2 take is persisted");
        require(restored.conversationUrl().endsWith(QStringLiteral("step1_take%1").arg(count - 1)),
                "continuation uses the selected step conversation");

        restored.regenerateStep(1, 1);
        startedStep = -1;
        restored.resume();
        QApplication::processEvents();
        require(startedStep == 1, "regeneration stays in step 2 before advancing");
        // Simulate the downloaded replacement so the gate can be checked
        // without a real generator, browser session, or quota consumption.
        for (auto &take : restored.takes())
        {
            if (take.stepIndex == 1) take.completed = true;
        }
        startedStep = -1;
        requestedStep = -1;
        restored.resume();
        QApplication::processEvents();
        require(requestedStep == 1 && startedStep == -1,
                "regenerated step must be selected again before advancing");
    }

    // Older projects may already contain every later video when an earlier
    // step is regenerated. Selecting that step must still finish the workflow.
    QTemporaryDir output;
    ProductShowcaseMultiVideoWorkflow completed;
    completed.configure(3, "Intro", 1, "Products", 1);
    for (auto &take : completed.takes()) take.completed = true;
    completed.setSelectedTakeIndex(0, 0);
    int completions = 0;
    QObject::connect(&completed, &AbstractMultiVideoWorkflow::allCompleted, &completed,
                     [&](const auto &) { ++completions; });
    completed.start(output.path(), output.path(), "test-backend", {}, nullptr, nullptr, {});
    require(completed.state() == AbstractMultiVideoWorkflow::State::Paused,
            "legacy completed videos still require missing intermediate selection");
    completed.selectTake(1, 0);
    require(completed.state() == AbstractMultiVideoWorkflow::State::Completed && completions == 1,
            "selection finishes the workflow even when no more takes need generation");
}


static QByteArray mediaCommand(const QString &program, const QStringList &args)
{
    QProcess process;
    process.start(program, args);
    require(process.waitForFinished(30000), "media fixture command finished");
    if (process.exitCode() != 0) std::cerr << process.readAllStandardError().constData();
    require(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0, "media fixture command succeeded");
    return process.readAllStandardOutput();
}

template<typename T>
static T awaitMedia(QCoro::Task<T> task)
{
    T result;
    bool done = false;
    auto collect = [&]() -> QCoro::Task<void> { result = co_await task; done = true; };
    auto running = collect();
    QElapsedTimer timer;
    timer.start();
    while (!done && timer.elapsed() < 30000)
    {
        QApplication::processEvents();
        QThread::msleep(10);
    }
    require(done, "media coroutine completed");
    return result;
}

static double videoDuration(const QString &path)
{
    return mediaCommand("ffprobe", {"-v", "error", "-show_entries", "format=duration",
        "-of", "default=noprint_wrappers=1:nokey=1", path}).trimmed().toDouble();
}

static QColor videoPixel(const QString &path, double seconds)
{
    const QByteArray png = mediaCommand("ffmpeg", {"-v", "error", "-ss", QString::number(seconds),
        "-i", path, "-frames:v", "1", "-f", "image2pipe", "-c:v", "png", "-"});
    const auto image = QImage::fromData(png);
    require(!image.isNull(), "decode sample frame");
    return image.pixelColor(image.width() / 2, image.height() / 2);
}

static void waitForMerge(ProductShowcaseMultiVideoWorkflow &workflow)
{
    QElapsedTimer timer;
    timer.start();
    while (workflow.isMerging() && timer.elapsed() < 30000)
    {
        QApplication::processEvents();
        QThread::msleep(10);
    }
    require(!workflow.isMerging(), "automatic merge completed");
    require(QFile::exists(workflow.mergedVideoPath()), "final video exists");
}

static void checkVideoClips(const QDir &root)
{
    VideoGeneratorGemini gemini;
    require(gemini.continuationDurationSeconds({}) == 10.0, "Gemini default segment length");
    require(gemini.continuationDurationSeconds({{"continuationDurationSec", 8.0}}) == 8.0, "provider duration configurable");
    bool hasCloseBrowserSetting = false;
    for (const auto &spec : gemini.availableSettings())
    {
        if (spec.key == QStringLiteral("closeBrowserOnFinish"))
        {
            hasCloseBrowserSetting = true;
            require(spec.defaultValue.toBool() == true, "closeBrowserOnFinish defaults to true");
            break;
        }
    }
    require(hasCloseBrowserSetting, "Gemini backend has closeBrowserOnFinish setting");

    require(!gemini.isWorkerRunning(), "gemini worker not running initially");
    gemini.stopWorker();
    require(!gemini.isWorkerRunning(), "stopWorker is safe when no worker running");
    AbstractVideoGenerator::stopAllWorkers();

    FakeGenerator other;
    require(other.continuationDurationSeconds({}) == 0, "other providers preserve their downloads");

    const QString red = root.filePath("red.mp4");
    const QString green = root.filePath("green.mp4");
    const QString combined = root.filePath("combined.mp4");
    mediaCommand("ffmpeg", {"-v", "error", "-y", "-f", "lavfi", "-i", "color=red:s=160x120:d=1:r=30",
        "-f", "lavfi", "-i", "sine=frequency=440:duration=1", "-c:v", "libx264", "-c:a", "aac", "-shortest", red});
    mediaCommand("ffmpeg", {"-v", "error", "-y", "-f", "lavfi", "-i", "color=green:s=120x160:d=1:r=24",
        "-c:v", "libx264", green});
    mediaCommand("ffmpeg", {"-v", "error", "-y", "-f", "lavfi", "-i", "color=red:s=160x120:d=1:r=30",
        "-f", "lavfi", "-i", "color=blue:s=160x120:d=1:r=30", "-filter_complex",
        "[0:v][1:v]concat=n=2:v=1:a=0[v]", "-map", "[v]", "-c:v", "libx264", combined});
    const auto clip = awaitMedia(VideoClipProcessing::trimTail(combined, 1.0));
    require(clip.error.isEmpty() && clip.path != combined, "trim cumulative video");
    require(qAbs(videoDuration(clip.path) - 1.0) < 0.06, "tail duration is one second");
    require(videoPixel(clip.path, 0.1).blue() > 200 && videoPixel(clip.path, 0.8).blue() > 200,
        "tail contains only new blue segment, not red prefix");
    require(awaitMedia(VideoClipProcessing::trimTail(red, 1.0)).path == red, "equal length unchanged");
    require(awaitMedia(VideoClipProcessing::trimTail(red, 2.0)).path == red, "short clip unchanged");
    require(awaitMedia(VideoClipProcessing::trimTail(combined, 0)).path == combined, "disabled trim unchanged");

    // Smart prefix-overlap continuation preparation (standalone vs 2-step Gemini merge vs 3-turn cumulative):
    const QString standaloneJitter = root.filePath("standalone_jitter.mp4");
    const QString standaloneLong = root.filePath("standalone_long_green.mp4");
    const QString mergedUneven = root.filePath("merged_uneven.mp4");
    const QString mergedThreeTurns = root.filePath("merged_three_turns.mp4");
    mediaCommand("ffmpeg", {"-v", "error", "-y", "-f", "lavfi", "-i", "color=green:s=160x120:d=1.02:r=30",
        "-c:v", "libx264", standaloneJitter});
    mediaCommand("ffmpeg", {"-v", "error", "-y", "-f", "lavfi", "-i", "color=green:s=160x120:d=2.0:r=30",
        "-c:v", "libx264", standaloneLong});
    mediaCommand("ffmpeg", {"-v", "error", "-y",
        "-f", "lavfi", "-i", "color=red:s=160x120:d=1.0:r=30",
        "-f", "lavfi", "-i", "color=blue:s=160x120:d=0.7:r=30",
        "-filter_complex", "[0:v][1:v]concat=n=2:v=1:a=0[v]", "-map", "[v]", "-c:v", "libx264", mergedUneven});
    mediaCommand("ffmpeg", {"-v", "error", "-y",
        "-f", "lavfi", "-i", "color=red:s=160x120:d=1.0:r=30",
        "-f", "lavfi", "-i", "color=green:s=160x120:d=1.0:r=30",
        "-f", "lavfi", "-i", "color=blue:s=160x120:d=1.0:r=30",
        "-filter_complex", "[0:v][1:v][2:v]concat=n=3:v=1:a=0[v]", "-map", "[v]", "-c:v", "libx264", mergedThreeTurns});

    // 1) Standalone ~1.02s clip (minor muxer jitter): untouched, no re-encode
    const auto prepStandalone = awaitMedia(VideoClipProcessing::prepareContinuation(standaloneJitter, red, 1.0));
    require(prepStandalone.error.isEmpty() && !prepStandalone.hadPrependedPrefix
            && prepStandalone.nativeMergedPath.isEmpty() && prepStandalone.path == standaloneJitter,
            "standalone continuation clip with minor duration jitter kept untouched");

    // 2) Standalone 2.0s clip whose opening frames do NOT match Step 1 (low SSIM): never trimmed!
    const auto prepLongStandalone = awaitMedia(VideoClipProcessing::prepareContinuation(standaloneLong, red, 1.0));
    require(prepLongStandalone.error.isEmpty() && !prepLongStandalone.hadPrependedPrefix
            && prepLongStandalone.nativeMergedPath.isEmpty() && prepLongStandalone.path == standaloneLong,
            "standalone >fallbackSeconds clip with non-matching prefix is kept whole without chopping start");

    // 3) Direct 2-step Gemini merge (1.0s red + 0.7s blue = 1.7s, where blind trimTail(1.0) would leave 0.3s duplicate red):
    const auto prepMerged2 = awaitMedia(VideoClipProcessing::prepareContinuation(mergedUneven, red, 1.0));
    require(prepMerged2.error.isEmpty() && prepMerged2.hadPrependedPrefix
            && prepMerged2.nativeMergedPath == mergedUneven
            && qAbs(videoDuration(prepMerged2.path) - 0.7) < 0.12
            && videoPixel(prepMerged2.path, 0.08).blue() > 200
            && videoPixel(prepMerged2.path, 0.08).red() < 50,
            "direct 2-step merge slices at exact Step 1 duration (zero red overlap) and exposes nativeMergedPath");

    // 4) Cumulative 3-turn merge (1.0s red + 1.0s green + 1.0s blue = 3.0s): extracts trailing blue without nativeMergedPath
    const auto prepMerged3 = awaitMedia(VideoClipProcessing::prepareContinuation(mergedThreeTurns, red, 1.0));
    require(prepMerged3.error.isEmpty() && prepMerged3.hadPrependedPrefix
            && prepMerged3.nativeMergedPath.isEmpty()
            && qAbs(videoDuration(prepMerged3.path) - 1.0) < 0.12
            && videoPixel(prepMerged3.path, 0.2).blue() > 200,
            "cumulative 3-turn merge extracts trailing segment and clears nativeMergedPath");

    // 5) Deterministic motion/freeze & multi-angle cut outcome grader (VideoClipProcessing::gradeClipMotion):
    const QString frozenOpeningClip = root.filePath("frozen_opening.mp4");
    const QString multiAngleMovingClip = root.filePath("multi_angle_moving.mp4");
    mediaCommand("ffmpeg", {"-v", "error", "-y",
        "-f", "lavfi", "-i", "color=red:s=160x120:d=1.8:r=30",
        "-f", "lavfi", "-i", "testsrc=s=160x120:d=1.6:r=30",
        "-filter_complex", "[0:v][1:v]concat=n=2:v=1:a=0[v]", "-map", "[v]", "-c:v", "libx264", frozenOpeningClip});
    mediaCommand("ffmpeg", {"-v", "error", "-y",
        "-f", "lavfi", "-i", "testsrc=s=160x120:d=1.1:r=30",
        "-f", "lavfi", "-i", "smptebars=s=160x120:d=0.15:r=30",
        "-f", "lavfi", "-i", "rgbtestsrc=s=160x120:d=1.1:r=30",
        "-f", "lavfi", "-i", "testsrc2=s=160x120:d=1.1:r=30",
        "-filter_complex", "[0:v][1:v][2:v][3:v]concat=n=4:v=1:a=0[v]", "-map", "[v]", "-c:v", "libx264", multiAngleMovingClip});

    VideoClipProcessing::MotionGrade gradeFrozen;
    {
        QEventLoop loop;
        auto task = VideoClipProcessing::gradeClipMotion(frozenOpeningClip, true);
        QCoro::connect(std::move(task), &loop, [&](VideoClipProcessing::MotionGrade g) {
            gradeFrozen = std::move(g);
            loop.quit();
        });
        loop.exec();
    }
    VideoClipProcessing::MotionGrade gradeMulti;
    {
        QEventLoop loop;
        auto task = VideoClipProcessing::gradeClipMotion(multiAngleMovingClip, true);
        QCoro::connect(std::move(task), &loop, [&](VideoClipProcessing::MotionGrade g) {
            gradeMulti = std::move(g);
            loop.quit();
        });
        loop.exec();
    }
    require(gradeFrozen.error.isEmpty() && gradeFrozen.durationSec >= 3.0 && gradeFrozen.openingFreezeSec >= 1.2,
            "gradeClipMotion detects >=1.2s static opening freeze");
    require(gradeMulti.error.isEmpty() && gradeMulti.durationSec >= 3.0
                && gradeMulti.openingFreezeSec < 0.5 && gradeMulti.sceneCutCount >= 2,
            "gradeClipMotion detects multi-angle scene cuts with zero opening freeze");
    require(gradeMulti.qualityScore >= gradeFrozen.qualityScore + 20,
            "gradeClipMotion ranks multi-angle moving video significantly higher than frozen-opening clip");

    ProductShowcaseMultiVideoWorkflow workflow;
    workflow.configure(2, "Intro", 1, "Continuation", 2);
    auto json = workflow.toJson();
    json["state"] = static_cast<int>(AbstractMultiVideoWorkflow::State::Completed);
    json["outputDir"] = root.path();
    workflow.fromJson(json);
    const QStringList paths{red, clip.path, green};
    for (int i = 0; i < paths.size(); ++i)
    {
        workflow.takes()[i].filePath = paths[i];
        workflow.takes()[i].completed = true;
    }
    workflow.updateMergedVideo();
    require(!workflow.isMerging(), "no merge before all selections");
    workflow.selectTake(1, 0);
    waitForMerge(workflow);
    require(qAbs(videoDuration(workflow.mergedVideoPath()) - 2.0) < 0.1, "merged clip duration");
    require(videoPixel(workflow.mergedVideoPath(), 0.2).red() > 200, "intro first in merge");
    require(videoPixel(workflow.mergedVideoPath(), 1.2).blue() > 200, "selected continuation second");
    require(mediaCommand("ffprobe", {"-v", "error", "-select_streams", "a:0", "-show_entries", "stream=codec_type",
        "-of", "default=noprint_wrappers=1:nokey=1", workflow.mergedVideoPath()}).trimmed() == "audio", "audio retained with silent clips");

    workflow.selectTake(1, 1);
    // Change again while ffmpeg is active, then choose green as the final selection.
    QTimer::singleShot(30, &workflow, [&] { workflow.selectTake(1, 0); });
    QTimer::singleShot(60, &workflow, [&] { workflow.selectTake(1, 1); });
    waitForMerge(workflow);
    const QColor updated = videoPixel(workflow.mergedVideoPath(), 1.2);
    require(updated.green() > 90 && updated.blue() < 50, "latest selection wins while merge runs");
    require(qAbs(videoDuration(workflow.mergedVideoPath()) - 2.0) < 0.1, "mixed sizes and frame rates merge");

    ProductShowcaseMultiVideoWorkflow restored;
    require(restored.loadFromFile(root.filePath("multi_video_workflow.json")), "reload merge selection manifest");
    restored.selectTake(1, 0);
    waitForMerge(restored);
    require(videoPixel(restored.mergedVideoPath(), 1.2).blue() > 200, "selection after reload rebuilds final");
    const auto previous = readFile(restored.mergedVideoPath());
    const auto invalid = awaitMedia(VideoClipProcessing::merge({root.filePath("missing.mp4")}, restored.mergedVideoPath()));
    require(!invalid.error.isEmpty() && readFile(restored.mergedVideoPath()) == previous,
        "failed merge preserves existing final video");
}

static void checkMultiVideoIdentity(PaneGeneration &pane, TableVideos &videos, const QDir &root)
{
    auto *table = pane.findChild<QTableView *>("tableViewProjects");
    auto *projects = pane.projectsModel();
    require(projects != nullptr, "project model available");
    require(!table->isColumnHidden(TableProjects::IND_NAME), "project name column is visible");
    require(!table->isColumnHidden(TableProjects::IND_TYPE), "project type column is visible");
    require(!table->isColumnHidden(TableProjects::IND_LAST_UPDATE), "project last update column is visible");
    require(table->model()->headerData(TableProjects::IND_LAST_UPDATE, Qt::Horizontal).toString() == QStringLiteral("Last update"), "header is Last update");
    require(table->isColumnHidden(TableProjects::IND_CREATED), "project created column is hidden");
    require(table->isColumnHidden(TableProjects::IND_ARCHIVED), "project archived column is hidden");
    const int row = projects->addMultiVideoProject("Completed multi-video", {});
    const QUuid projectId = projects->projectId(row);
    QStringList codes;
    for (int i = 0; i < 4; ++i)
    {
        const QUuid id = videos.addVideo({}, {}, "original", projectId);
        codes << videos.recordFromId(id)->shortCode;
    }
    const QString code = codes.last();
    const QDir outputDir = projects->projectGenerationsDir(row);
    const QDir finalDir = projects->generationDir(row, code);
    ProductShowcaseMultiVideoWorkflow workflow;
    workflow.configure(2, "Intro", 1, "Product", 1);
    auto json = workflow.toJson();
    json["outputDir"] = outputDir.absolutePath();
    json["projectDir"] = projects->projectDir(row).absolutePath();
    json["state"] = static_cast<int>(AbstractMultiVideoWorkflow::State::Completed);
    workflow.fromJson(json);
    for (auto &take : workflow.takes())
    {
        take.filePath = finalDir.filePath(take.expectedFileName);
        take.completed = true;
        require(QFile::copy(root.filePath("green.mp4"), take.filePath), "copy legacy take");
    }
    require(QFile::copy(root.filePath("combined.mp4"), finalDir.filePath("final_video.mp4")), "copy legacy final");
    const QDir legacyInputs(outputDir.filePath("step_1_inputs"));
    require(legacyInputs.mkpath("."), "create old step inputs");
    const QString processed = legacyInputs.filePath("processed.png");
    writeFile(processed, "processed input fixture");
    workflow.steps()[0].images.append({root.filePath("source.png"),
        AbstractMultiVideoWorkflow::ImageRegenOption::Regenerate, processed});
    const QDir legacyWork(outputDir.filePath("working_step1_take1"));
    require(legacyWork.mkpath("replay_inputs"), "create old working directory");
    writeFile(legacyWork.filePath("replay_inputs/image_1.png"), "saved replay image");
    writeFile(legacyWork.filePath("generation_config.json"), R"({"images":["replay_inputs/image_1.png"]})");
    require(workflow.saveToFile(outputDir.filePath("multi_video_workflow.json")), "save legacy root manifest");
    for (int i = 1; i < 4; ++i)
    {
        require(workflow.saveToFile(projects->generationDir(row, codes[i]).filePath("multi_video_workflow.json")),
            "save legacy duplicate manifest");
    }
    require(QFile::copy(root.filePath("red.mp4"), projects->generationDir(row, codes[1]).filePath("old_take.mp4")),
        "legacy folder retains a candidate");
    pane.selectProjectRow(row);
    auto *tree = pane.findChild<QTreeWidget *>("treeViewGenerations");
    require(tree->topLevelItemCount() == 1, "legacy retries display as one workflow");
    require(tree->currentItem() && tree->currentItem()->text(0) == code, "select latest workflow result automatically");
    require(tree->currentItem()->text(1) == "Final merged video", "label final instead of counting candidates");
    require(tree->currentItem()->childCount() >= 2, "multi-video workflow displays step prompt items");
    auto *step1Child = tree->currentItem()->child(0);
    require(step1Child->data(0, PaneGeneration::RoleIsPromptItem).toBool(), "step 1 child is prompt item");
    require(step1Child->data(0, PaneGeneration::RolePromptText).toString() == QStringLiteral("Intro"), "step 1 prompt matches");
    require(step1Child->isFirstColumnSpanned(), "step 1 prompt spans all columns");
    auto *step2Child = tree->currentItem()->child(1);
    require(step2Child->data(0, PaneGeneration::RoleIsPromptItem).toBool(), "step 2 child is prompt item");
    require(step2Child->data(0, PaneGeneration::RolePromptText).toString() == QStringLiteral("Product"), "step 2 prompt matches");
    tree->setCurrentItem(step1Child);
    require(QMetaObject::invokeMethod(&pane, "_copySelectedGenerationPrompt", Qt::DirectConnection), "copy prompt shortcut invoked");
    require(QGuiApplication::clipboard()->text() == QStringLiteral("Intro"), "copied step prompt to clipboard");
    require(pane.findChild<QFileSystemModel *>()->rootPath() == finalDir.absolutePath(),
        "file browser opens the selected result instead of four legacy folders");
    require(pane.findChild<QMediaPlayer *>()->source().toLocalFile() == finalDir.filePath("final_video.mp4"),
        "preview merged result");

    require(QMetaObject::invokeMethod(&pane, "_resumeMultiVideoGeneration", Qt::DirectConnection), "review existing workflow");
    ProductShowcaseMultiVideoWorkflow *active = nullptr;
    for (auto *candidate : pane.findChildren<ProductShowcaseMultiVideoWorkflow *>())
    {
        if (candidate->generationShortCode() == code && candidate->isMerging()) active = candidate;
    }
    require(active != nullptr, "migration schedules final rebuild");
    waitForMerge(*active);
    require(videos.recordsForProject(projectId).size() == 4, "review reuses code without adding records");
    require(finalDir.entryList({"*.mp4"}, QDir::Files) == QStringList{"final_video.mp4"}, "only final video at generation top level");
    for (const auto &take : active->takes())
    {
        require(QFileInfo(take.filePath).dir().dirName() == "takes" && QFile::exists(take.filePath), "candidates remain reviewable in takes folder");
    }
    require(QMetaObject::invokeMethod(&pane, "_resumeMultiVideoGeneration", Qt::DirectConnection), "review a second time");
    require(videos.recordsForProject(projectId).size() == 4, "second review keeps same identity");

    ProductShowcaseMultiVideoWorkflow restored;
    require(restored.loadFromFile(finalDir.filePath("multi_video_workflow.json")), "reload stable workflow identity");
    require(!outputDir.exists("multi_video_workflow.json"), "no redundant manifest beside final generation");
    require(!outputDir.exists("step_1_inputs") && !outputDir.exists("working_step1_take1"),
        "working folders moved out of generation root");
    require(restored.steps()[0].images[0].processedPath == finalDir.filePath("work/step_1_inputs/processed.png"),
        "saved processed image path follows moved inputs");
    require(readFile(restored.steps()[0].images[0].processedPath) == "processed input fixture", "processed image retained");
    require(readFile(finalDir.filePath("work/working_step1_take1/replay_inputs/image_1.png")) == "saved replay image",
        "replay inputs preserved after moving work folder");
    require(!projects->generationDir(row, codes[0], false).exists(), "view never recreates a removed generation folder");
    require(restored.generationShortCode() == code, "short code persisted");
    restored.regenerateStep(1, 1, false);
    auto &newTake = restored.takes().last();
    newTake.filePath = outputDir.filePath(newTake.expectedFileName);
    require(QFile::copy(root.filePath("red.mp4"), newTake.filePath), "new candidate fixture");
    newTake.completed = true;
    auto regenerated = restored.toJson();
    regenerated["state"] = static_cast<int>(AbstractMultiVideoWorkflow::State::Completed);
    restored.fromJson(regenerated);
    QString error;
    require(restored.prepareGeneration(restored.generationShortCode(), &error), "save regenerated candidate into same generation");
    restored.selectTake(1, 1);
    waitForMerge(restored);
    require(restored.generationShortCode() == code, "regeneration preserves short code");
    require(restored.mergedVideoPath() == finalDir.filePath("final_video.mp4"), "regeneration replaces same final video");
    require(videoPixel(restored.mergedVideoPath(), 1.2).red() > 200, "newly selected take appears in final");

    // Published history is not hidden with superseded, unpublished retries.
    videos.setPublished(videos.recordFromShortCode(codes[1])->id, true);
    pane.selectProjectRow(0);
    pane.selectProjectRow(row);
    require(tree->topLevelItemCount() == 2, "published older result stays visible");
}

static void checkInspirationModelsAndPane(const QDir &parentRoot)
{
    QTemporaryDir tempInspiration;
    require(tempInspiration.isValid(), "temporary inspiration working directory");
    const QDir root(tempInspiration.path());
    WorkingDirectoryManager::instance()->setWorkingDir(root);

    // 1. Test PreferredHashtags table model, addRow, addHashtag, setData, removeRows, and persistence
    {
        PreferredHashtags hashtags(root.path());
        hashtags.setHashtags({});
        require(hashtags.rowCount() == 0, "hashtags starts empty");
        require(hashtags.columnCount() == 2, "hashtags has 2 columns (tag, source)");

        hashtags.addHashtag("#firstTag", PreferredHashtags::SOURCE_HUMAN);
        hashtags.addHashtag("#secondTag", PreferredHashtags::SOURCE_AI);
        require(hashtags.rowCount() == 2, "two hashtags added");
        require(hashtags.data(hashtags.index(0, PreferredHashtags::IND_TAG)).toString() == "#firstTag", "tag 0 correct");
        require(hashtags.data(hashtags.index(0, PreferredHashtags::IND_SOURCE)).toString() == PreferredHashtags::SOURCE_HUMAN, "source 0 is Human");
        require(hashtags.data(hashtags.index(1, PreferredHashtags::IND_TAG)).toString() == "#secondTag", "tag 1 correct");
        require(hashtags.data(hashtags.index(1, PreferredHashtags::IND_SOURCE)).toString() == PreferredHashtags::SOURCE_AI, "source 1 is AI");

        // Verify onlyHuman filtering
        require(hashtags.hashtags(false).size() == 2, "both hashtags returned when onlyHuman is false");
        require(hashtags.hashtags(true).size() == 1, "only 1 hashtag returned when onlyHuman is true");
        require(hashtags.hashtags(true).first() == "#firstTag", "human hashtag is #firstTag");
        require(hashtags.asPromptSection(true).contains("#firstTag"), "human prompt section contains #firstTag");
        require(!hashtags.asPromptSection(true).contains("#secondTag"), "human prompt section does not contain #secondTag");
        require(hashtags.asPromptSection(false).contains("#secondTag"), "both prompt section contains #secondTag");

        // Edit via setData
        hashtags.setData(hashtags.index(0, PreferredHashtags::IND_SOURCE), PreferredHashtags::SOURCE_AI, Qt::EditRole);
        require(hashtags.data(hashtags.index(0, PreferredHashtags::IND_SOURCE)).toString() == PreferredHashtags::SOURCE_AI, "source edited to AI");

        // addRow
        hashtags.addRow(PreferredHashtags::SOURCE_HUMAN);
        require(hashtags.rowCount() == 3, "addRow creates row");

        // Reload from disk to verify persistence
        PreferredHashtags reloaded(root.path());
        require(reloaded.rowCount() == 3, "reloaded has 3 items");
        require(reloaded.data(reloaded.index(0, PreferredHashtags::IND_SOURCE)).toString() == PreferredHashtags::SOURCE_AI, "reloaded item 0 has AI source");

        // removeRows
        hashtags.removeRow(1);
        require(hashtags.rowCount() == 2, "removed row 1");

        // 1b. Test viral 4+1 hashtag laddering prompt and optimization
        hashtags.setHashtags({QStringLiteral("#fashion"), QStringLiteral("#ootd"),
                              QStringLiteral("#style"), QStringLiteral("#heels")});

        // Test viralHashtagPromptSection
        const QString promptWithKw = hashtags.viralHashtagPromptSection(QStringLiteral("evening dress"));
        require(promptWithKw.contains("Viral 4+1", Qt::CaseInsensitive), "viral hashtag prompt mentions 4+1");
        require(promptWithKw.contains("#eveningdress"), "viral hashtag prompt contains SEO keyword tag");
        require(promptWithKw.contains("#fashion") && promptWithKw.contains("#ootd"), "viral hashtag prompt includes preferred tags");

        const QString emptyPrompt = PreferredHashtags::viralHashtagPromptSection({}, QStringLiteral("shoes"));
        require(emptyPrompt.contains("#shoes"), "empty preferred prompt includes keyword tag");

        // Test optimizeDescriptionHashtags
        // Candidate description with >5 hashtags and multiple hallucinated tags:
        const QString rawDesc = QStringLiteral(
            "Elevate your evening look with pure confidence. "
            "#eveningdress #fashion #ootd #hallucinated1 #hallucinated2 #hallucinated3 #style qs0042");

        QStringList newTags;
        const QString optimized = PreferredHashtags::optimizeDescriptionHashtags(
            rawDesc, QStringLiteral("evening dress"), hashtags.hashtags(), &newTags);

        // Verification of 4+1:
        // - Keyword tag: #eveningdress
        // - Preferred tags from candidates: #fashion, #ootd, #style (3 tags)
        // - At most 1 new tag: #hallucinated1
        // - Dropped: #hallucinated2, #hallucinated3
        // - Preserved shortcode: qs0042
        require(newTags.size() == 1, "exactly 1 new discovery tag accepted");
        require(newTags.first() == QStringLiteral("#hallucinated1"), "first new tag was accepted");
        require(optimized.contains("#eveningdress"), "optimized contains SEO keyword tag");
        require(optimized.contains("#fashion"), "optimized contains preferred tag #fashion");
        require(optimized.contains("#ootd"), "optimized contains preferred tag #ootd");
        require(optimized.contains("#hallucinated1"), "optimized contains accepted new tag");
        require(!optimized.contains("#hallucinated2"), "optimized dropped second hallucinated tag");
        require(!optimized.contains("#hallucinated3"), "optimized dropped third hallucinated tag");
        require(optimized.endsWith(QStringLiteral("qs0042")), "optimized preserved tracking shortcode at end");

        // Verify member optimizeDescriptionHashtags registers new tag into model as SOURCE_AI
        const int prevCount = hashtags.rowCount();
        const QString optimized2 = hashtags.optimizeDescriptionHashtags(
            QStringLiteral("Step out in bold luxury. #fashion #ootd #newDiscoveryTag"),
            QStringLiteral("luxury"));
        require(hashtags.rowCount() == prevCount + 1, "model row count incremented by 1 for new tag");
        require(hashtags.data(hashtags.index(hashtags.rowCount() - 1, PreferredHashtags::IND_TAG)).toString()
                == QStringLiteral("#newDiscoveryTag"), "new tag is #newDiscoveryTag");
        require(hashtags.data(hashtags.index(hashtags.rowCount() - 1, PreferredHashtags::IND_SOURCE)).toString()
                == PreferredHashtags::SOURCE_AI, "new tag source is AI");

        // Verify persistence of newly registered AI tag
        PreferredHashtags reloadedAi(root.path());
        require(reloadedAi.hashtags().contains(QStringLiteral("#newDiscoveryTag")),
                "newly discovered tag persisted to preferred_hashtags.json");
    }

    // 2. Test FavoriteHooks table model, persistence, and asPromptSection
    {
        FavoriteHooks hooks(root.path());
        hooks.setHooks({});
        require(hooks.rowCount() == 0, "hooks starts empty");
        require(hooks.columnCount() == 2, "hooks has 2 columns");

        hooks.addHook("The heel that owns the room.", FavoriteHooks::SOURCE_HUMAN);
        hooks.addHook("Step into power.", FavoriteHooks::SOURCE_AI);
        require(hooks.rowCount() == 2, "two hooks added");
        require(hooks.data(hooks.index(0, FavoriteHooks::IND_HOOK)).toString() == "The heel that owns the room.", "hook 0 text");
        require(hooks.data(hooks.index(0, FavoriteHooks::IND_SOURCE)).toString() == FavoriteHooks::SOURCE_HUMAN, "hook 0 source");
        require(hooks.data(hooks.index(1, FavoriteHooks::IND_SOURCE)).toString() == FavoriteHooks::SOURCE_AI, "hook 1 source");

        // Verify clean hooks() list and onlyHuman filtering
        const QStringList hookList = hooks.hooks();
        require(hookList.size() == 2, "hookList size 2");
        require(hookList[0] == "The heel that owns the room.", "hook 0 in list");
        require(!hooks.asPromptSection().contains("[Human]"), "prompt section has no [Human] tag");
        require(hooks.hooks(true).size() == 1, "only 1 hook returned when onlyHuman is true");
        require(hooks.asPromptSection(true).contains("The heel that owns the room."), "human section contains human hook");
        require(!hooks.asPromptSection(true).contains("Step into power."), "human section does not contain AI hook");
        require(hooks.asPromptSection(false).contains("Step into power."), "both section contains AI hook");

        // Reload from disk to verify markdown persistence with [Human]/[AI]
        FavoriteHooks reloaded(root.path());
        require(reloaded.rowCount() == 2, "reloaded hooks size 2");
        require(reloaded.data(reloaded.index(1, FavoriteHooks::IND_SOURCE)).toString() == FavoriteHooks::SOURCE_AI, "reloaded hook 1 is AI");
    }

    // 3. Test FavoriteVideoPrompts table model and persistence
    {
        FavoriteVideoPrompts prompts(root.path());
        prompts.setPrompts({});
        require(prompts.rowCount() == 0, "prompts starts empty");
        require(prompts.columnCount() == 2, "prompts has 2 columns");

        prompts.addPrompt("Fast cut on the heels, vertical 9:16.", FavoriteVideoPrompts::SOURCE_HUMAN);
        prompts.addPrompt("Dynamic zoom and beat sync.", FavoriteVideoPrompts::SOURCE_AI);
        require(prompts.rowCount() == 2, "two prompts added");
        require(prompts.data(prompts.index(0, FavoriteVideoPrompts::IND_SOURCE)).toString() == FavoriteVideoPrompts::SOURCE_HUMAN, "prompt 0 source");
        require(prompts.data(prompts.index(1, FavoriteVideoPrompts::IND_SOURCE)).toString() == FavoriteVideoPrompts::SOURCE_AI, "prompt 1 source");

        // Verify onlyHuman filtering
        require(prompts.prompts(false).size() == 2, "both prompts returned");
        require(prompts.prompts(true).size() == 1, "only 1 prompt returned when onlyHuman is true");
        require(prompts.asPromptSection(true).contains("Fast cut on the heels, vertical 9:16."), "human section contains human prompt");
        require(!prompts.asPromptSection(true).contains("Dynamic zoom and beat sync."), "human section does not contain AI prompt");
        require(prompts.asPromptSection(false).contains("Dynamic zoom and beat sync."), "both section contains AI prompt");

        // Reload from disk
        FavoriteVideoPrompts reloaded(root.path());
        require(reloaded.rowCount() == 2, "reloaded prompts size 2");
        require(reloaded.data(reloaded.index(1, FavoriteVideoPrompts::IND_SOURCE)).toString() == FavoriteVideoPrompts::SOURCE_AI, "reloaded prompt 1 is AI");
    }

    // 3b. Test ensureImperativeVideoPrefix and ensureVideoPrompt
    {
        // Empty / whitespace
        require(ensureImperativeVideoPrefix(QString{}).isEmpty(), "empty prompt stays empty");
        require(ensureImperativeVideoPrefix(QStringLiteral("   ")).isEmpty(), "whitespace prompt becomes empty");

        // Bare prompt gets prepended with "Generate a video: "
        const QString bare = QStringLiteral("A tall model with long legs poses and walks elegantly wearing black high heels.");
        const QString imperative = ensureImperativeVideoPrefix(bare);
        require(imperative == QStringLiteral("Generate a video: A tall model with long legs poses and walks elegantly wearing black high heels."),
                "bare prompt receives Generate a video prefix");

        // Already imperative prompts are preserved
        require(ensureImperativeVideoPrefix(QStringLiteral("Generate a video: A tall model poses."))
                == QStringLiteral("Generate a video: A tall model poses."), "already imperative prompt preserved");
        require(ensureImperativeVideoPrefix(QStringLiteral("Generate a video of a woman walking"))
                == QStringLiteral("Generate a video of a woman walking"), "generate video of preserved");
        require(ensureImperativeVideoPrefix(QStringLiteral("Generate a 9:16 vertical video of shoes"))
                == QStringLiteral("Generate a 9:16 vertical video of shoes"), "generate with format words preserved");
        require(ensureImperativeVideoPrefix(QStringLiteral("Create a video: drone shot over beach"))
                == QStringLiteral("Create a video: drone shot over beach"), "create video preserved");
        require(ensureImperativeVideoPrefix(QStringLiteral("Génère une vidéo de mannequin"))
                == QStringLiteral("Génère une vidéo de mannequin"), "french genere une video preserved");

        // "Video of ..." and "Video: ..." conversions
        require(ensureImperativeVideoPrefix(QStringLiteral("Video of a sleek sports car."))
                == QStringLiteral("Generate a video of a sleek sports car."), "Video of converted to Generate a video of");
        require(ensureImperativeVideoPrefix(QStringLiteral("Video: Close-up on the heels."))
                == QStringLiteral("Generate a video: Close-up on the heels."), "Video: converted to Generate a video:");

        // ensureVideoPrompt combines imperative prefix and format suffix
        const QString fullPrompt = ensureVideoPrompt(bare, QStringLiteral("vertical (9:16)"));
        require(fullPrompt == QStringLiteral("Generate a video: A tall model with long legs poses and walks elegantly wearing black high heels. Video format: vertical (9:16)."),
                "ensureVideoPrompt enforces both imperative prefix and format label");

        // Idempotency: re-running ensureVideoPrompt on the output leaves it unchanged
        require(ensureVideoPrompt(fullPrompt, QStringLiteral("vertical (9:16)")) == fullPrompt,
                "ensureVideoPrompt is idempotent");
    }

    // 4. Test PaneInspiration setup, spin boxes, only-human checkboxes, and settings persistence
    {
        PreferredHashtags hashtags(root.path());
        FavoriteHooks hooks(root.path());
        FavoriteVideoPrompts prompts(root.path());
        AvailableCliTable cliTable;
        {
            PaneInspiration pane(&hashtags, &hooks, &prompts, &cliTable);
            auto *tabWidget = pane.findChild<QTabWidget *>("tabWidgetInspiration");
            require(tabWidget != nullptr, "PaneInspiration has tabWidgetInspiration");
            require(tabWidget->count() == 4, "PaneInspiration has 4 tabs");
            require(pane.findChild<QTableView *>("tableViewHashtags") != nullptr, "has tableViewHashtags");
            require(pane.findChild<QTableView *>("tableViewHooks") != nullptr, "has tableViewHooks");
            require(pane.findChild<QTableView *>("tableViewPrompts") != nullptr, "has tableViewPrompts");
            require(pane.findChild<QTableView *>("tableViewCreatorSearchKeywords") != nullptr, "has tableViewCreatorSearchKeywords");
            require(pane.findChild<QComboBox *>("comboCliHashtag") != nullptr, "has comboCliHashtag");
            require(pane.findChild<QPlainTextEdit *>("editPromptHashtag") != nullptr, "has editPromptHashtag");
            require(!pane.findChild<QPlainTextEdit *>("editPromptHashtag")->toPlainText().isEmpty(), "editPromptHashtag prefilled with default prompt");

            // Verify spin boxes default to 10
            auto *spinHashtag = pane.findChild<QSpinBox *>("spinCountHashtag");
            require(spinHashtag != nullptr, "has spinCountHashtag");
            require(spinHashtag->value() == 10, "spinCountHashtag defaults to 10");

            auto *spinHook = pane.findChild<QSpinBox *>("spinCountHook");
            require(spinHook != nullptr, "has spinCountHook");
            require(spinHook->value() == 10, "spinCountHook defaults to 10");

            auto *spinPrompt = pane.findChild<QSpinBox *>("spinCountPrompt");
            require(spinPrompt != nullptr, "has spinCountPrompt");
            require(spinPrompt->value() == 10, "spinCountPrompt defaults to 10");

            // Verify onlyHuman checkboxes default to unchecked (both human and AI)
            auto *checkHashtag = pane.findChild<QCheckBox *>("checkOnlyHumanHashtag");
            require(checkHashtag != nullptr, "has checkOnlyHumanHashtag");
            require(!checkHashtag->isChecked(), "checkOnlyHumanHashtag defaults to unchecked");

            auto *checkHook = pane.findChild<QCheckBox *>("checkOnlyHumanHook");
            require(checkHook != nullptr, "has checkOnlyHumanHook");
            require(!checkHook->isChecked(), "checkOnlyHumanHook defaults to unchecked");

            auto *checkPrompt = pane.findChild<QCheckBox *>("checkOnlyHumanPrompt");
            require(checkPrompt != nullptr, "has checkOnlyHumanPrompt");
            require(!checkPrompt->isChecked(), "checkOnlyHumanPrompt defaults to unchecked");

            // Change spin box and checkbox values to test persistence to working directory settings
            spinHashtag->setValue(15);
            spinHook->setValue(7);
            spinPrompt->setValue(20);
            checkHashtag->setChecked(true);
            checkPrompt->setChecked(true);

            // Change prompt text to test persistence to working directory settings
            auto *editPromptHashtag = pane.findChild<QPlainTextEdit *>("editPromptHashtag");
            auto *editPromptHook = pane.findChild<QPlainTextEdit *>("editPromptHook");
            auto *editPromptPrompt = pane.findChild<QPlainTextEdit *>("editPromptPrompt");
            require(editPromptHashtag != nullptr, "has editPromptHashtag");
            require(editPromptHook != nullptr, "has editPromptHook");
            require(editPromptPrompt != nullptr, "has editPromptPrompt");

            editPromptHashtag->setPlainText("Custom hashtag prompt for testing");
            editPromptHook->setPlainText("Custom hook prompt for testing");
            editPromptPrompt->setPlainText("Custom video prompt for testing");
        }

        // Verify values were persisted in working directory settings
        auto settings = WorkingDirectoryManager::instance()->settings();
        require(settings->value("Inspiration/HashtagsCount").toInt() == 15, "HashtagsCount persisted as 15");
        require(settings->value("Inspiration/HooksCount").toInt() == 7, "HooksCount persisted as 7");
        require(settings->value("Inspiration/PromptsCount").toInt() == 20, "PromptsCount persisted as 20");
        require(settings->value("Inspiration/HashtagsOnlyHuman").toBool() == true, "HashtagsOnlyHuman persisted as true");
        require(settings->value("Inspiration/HooksOnlyHuman").toBool() == false, "HooksOnlyHuman persisted as false");
        require(settings->value("Inspiration/PromptsOnlyHuman").toBool() == true, "PromptsOnlyHuman persisted as true");
        require(settings->value("Inspiration/HashtagsPrompt").toString() == "Custom hashtag prompt for testing", "HashtagsPrompt persisted");
        require(settings->value("Inspiration/HooksPrompt").toString() == "Custom hook prompt for testing", "HooksPrompt persisted");
        require(settings->value("Inspiration/PromptsPrompt").toString() == "Custom video prompt for testing", "PromptsPrompt persisted");

        // Open a new PaneInspiration and verify restored values
        {
            PaneInspiration paneRestored(&hashtags, &hooks, &prompts, &cliTable);
            require(paneRestored.findChild<QSpinBox *>("spinCountHashtag")->value() == 15, "restored spinCountHashtag is 15");
            require(paneRestored.findChild<QSpinBox *>("spinCountHook")->value() == 7, "restored spinCountHook is 7");
            require(paneRestored.findChild<QSpinBox *>("spinCountPrompt")->value() == 20, "restored spinCountPrompt is 20");
            require(paneRestored.findChild<QCheckBox *>("checkOnlyHumanHashtag")->isChecked() == true, "restored checkOnlyHumanHashtag is checked");
            require(paneRestored.findChild<QCheckBox *>("checkOnlyHumanHook")->isChecked() == false, "restored checkOnlyHumanHook is unchecked");
            require(paneRestored.findChild<QCheckBox *>("checkOnlyHumanPrompt")->isChecked() == true, "restored checkOnlyHumanPrompt is checked");
            require(paneRestored.findChild<QPlainTextEdit *>("editPromptHashtag")->toPlainText() == "Custom hashtag prompt for testing", "restored editPromptHashtag");
            require(paneRestored.findChild<QPlainTextEdit *>("editPromptHook")->toPlainText() == "Custom hook prompt for testing", "restored editPromptHook");
            require(paneRestored.findChild<QPlainTextEdit *>("editPromptPrompt")->toPlainText() == "Custom video prompt for testing", "restored editPromptPrompt");
        }
    }

    // Restore working directory to parentRoot
    WorkingDirectoryManager::instance()->setWorkingDir(parentRoot);
}

class FakeSocialAccount : public AbstractSocialAccount
{
public:
    mutable AccountVideosResult nextAccountVideosResult;
    mutable VideoStatistics nextVideoResult;

    QString getId() const override { return QStringLiteral("test-social"); }
    QString getName() const override { return QStringLiteral("TestSocial"); }

    QCoro::Task<Statistics> fetchStatistics(const QString &) const override
    {
        Statistics r;
        r.followers = nextAccountVideosResult.followers;
        r.views = nextAccountVideosResult.views;
        r.likes = nextAccountVideosResult.likes;
        co_return r;
    }

    QSet<StatSource> supportedVideoStatSources() const override
    {
        return {StatSource::PublicView};
    }

    QCoro::Task<VideoStatistics> fetchVideoStatistics(const QString &, StatSource) const override
    {
        co_await QCoro::sleepFor(std::chrono::milliseconds(5));
        co_return nextVideoResult;
    }

    bool supportsAccountVideoStatistics() const override
    {
        return true;
    }

    mutable QStringList lastKnownShortCodes;

    QCoro::Task<AccountVideosResult> fetchAccountVideoStatistics(
        const QString &,
        const QStringList &knownShortCodes = {}) const override
    {
        lastKnownShortCodes = knownShortCodes;
        co_await QCoro::sleepFor(std::chrono::milliseconds(5));
        co_return nextAccountVideosResult;
    }
};

static void checkPropertyRetrieveStatistics(const QDir &root)
{
    // 1. Short code extraction
    require(AbstractSocialAccount::extractShortCode(QStringLiteral("Check out these heels! #fashion #qs0001 #style"))
            == QStringLiteral("QS-0001"), "extract #qs0001");
    require(AbstractSocialAccount::extractShortCode(QStringLiteral("Caption with #QS0042 uppercase"))
            == QStringLiteral("QS-0042"), "extract #QS0042");
    require(AbstractSocialAccount::extractShortCode(QStringLiteral("Direct QS-0007 code"))
            == QStringLiteral("QS-0007"), "extract QS-0007");
    require(AbstractSocialAccount::extractShortCode(QStringLiteral("Check out these heels! #tag1 #tag2 #tag3 #tag4 #tag5 qs0001"))
            == QStringLiteral("QS-0001"), "extract qs0001 without #");
    require(AbstractSocialAccount::extractShortCode(QStringLiteral("Caption with qs0042 lowercase"))
            == QStringLiteral("QS-0042"), "extract qs0042 without #");
    require(AbstractSocialAccount::extractShortCode(QStringLiteral("Caption with QS0042 uppercase"))
            == QStringLiteral("QS-0042"), "extract QS0042 without #");
    require(AbstractSocialAccount::extractShortCode(QStringLiteral("Caption with qs-0007 lowercase hyphen"))
            == QStringLiteral("QS-0007"), "extract qs-0007");
    require(AbstractSocialAccount::extractShortCode(QStringLiteral("No short code here #fashion")).isEmpty(),
            "empty when no short code");

    // 2. Built-in accounts registered via Recorder: only TikTok supports account video statistics
    const auto &allSocial = AbstractSocialAccount::ALL_SOCIAL_ACCOUNTS();
    require(allSocial.contains(QStringLiteral("tiktok")), "tiktok registered");
    require(allSocial.contains(QStringLiteral("pinterest")), "pinterest registered");
    require(allSocial.contains(QStringLiteral("youtube")), "youtube registered");
    require(allSocial.contains(QStringLiteral("instagram")), "instagram registered");
    require(allSocial.value(QStringLiteral("tiktok"))->supportsAccountVideoStatistics(),
            "tiktok supports account video statistics");
    require(!allSocial.value(QStringLiteral("pinterest"))->supportsAccountVideoStatistics(),
            "pinterest does not support account video statistics yet");
    require(!allSocial.value(QStringLiteral("youtube"))->supportsAccountVideoStatistics(),
            "youtube does not support account video statistics yet");
    require(!allSocial.value(QStringLiteral("instagram"))->supportsAccountVideoStatistics(),
            "instagram does not support account video statistics yet");

    // 3. Test PaneProperties "Retrieve statistics" flow
    FakeSocialAccount fakeSocial;
    AbstractSocialAccount::Recorder socialReg(&fakeSocial);

    QTemporaryDir statDir;
    require(statDir.isValid(), "statDir valid");
    const QDir dir(statDir.path());

    TableAccounts accounts(dir.path());
    TableVideos videos(dir.path());
    TreeProperties props(dir.filePath("props_stats.json"));
    TreeProperties arch(dir.filePath("arch_stats.json"));
    props.setVideosModel(&videos);
    arch.setVideosModel(&videos);

    const QModelIndex propIdx = props.addProperty(QStringLiteral("Camera Angle"));
    const QModelIndex valIdx = props.addValue(propIdx, QStringLiteral("Low Angle"),
                                              QStringLiteral("shot from a dramatic low angle"));
    const QUuid valUuid = valIdx.data(TreeProperties::RoleId).toUuid();

    const QUuid videoId = videos.addVideo({valUuid}, {}, QStringLiteral("original"));
    const QString shortCode = videos.recordFromId(videoId)->shortCode; // e.g. "QS-0001"
    const QString codeHashtag = QStringLiteral("#qs") + shortCode.mid(3); // e.g. "#qs0001"
    const QString codeWithoutHash = QStringLiteral("qs") + shortCode.mid(3).toLower(); // e.g. "qs0001"

    require(videos.recordFromShortCode(codeHashtag) != nullptr, "recordFromShortCode matches legacy #qs0001");
    require(videos.recordFromShortCode(codeWithoutHash) != nullptr, "recordFromShortCode matches new qs0001 without #");
    require(videos.recordFromShortCode(shortCode) != nullptr, "recordFromShortCode matches QS-0001");

    // Register a supported account and an unsupported account (Instagram) in TableAccounts
    accounts.addAccount();
    accounts.setData(accounts.index(0, TableAccounts::IND_TYPE), QStringLiteral("TestSocial"));
    accounts.setData(accounts.index(0, TableAccounts::IND_URL), QStringLiteral("https://example.com/@brand"));
    accounts.addAccount();
    accounts.setData(accounts.index(1, TableAccounts::IND_TYPE), QStringLiteral("Instagram"));
    accounts.setData(accounts.index(1, TableAccounts::IND_URL), QStringLiteral("https://instagram.com/brand"));

    // Prepare fake social response
    fakeSocial.nextAccountVideosResult.followers = 1000;
    fakeSocial.nextAccountVideosResult.views = 500;
    fakeSocial.nextAccountVideosResult.likes = 50;
    AbstractSocialAccount::AccountPostStatistics post;
    post.postUrl = QStringLiteral("https://example.com/@brand/video/12345");
    post.caption = QStringLiteral("Walking with confidence ") + codeHashtag + QStringLiteral(" #heels");
    post.stats.views = 500;
    post.stats.likes = 50;
    post.stats.comments = 10;
    post.stats.shares = 20;
    post.publishDate = QDateTime::currentDateTimeUtc().addDays(-2);
    fakeSocial.nextAccountVideosResult.posts = {post};

    PaneProperties paneProps(&props, &arch, &videos, &accounts);
    auto *btnRetrieve = paneProps.findChild<QPushButton *>(QStringLiteral("buttonRetrieveStatistics"));
    require(btnRetrieve != nullptr, "buttonRetrieveStatistics exists in PaneProperties");
    require(btnRetrieve->text() == QStringLiteral("Retrieve statistics"), "button label is Retrieve statistics");

    bool sawNotSupportedDialog = false;
    QTimer dialogWatcher;
    QObject::connect(&dialogWatcher, &QTimer::timeout, [&]() {
        for (QWidget *w : QApplication::topLevelWidgets())
        {
            if (auto *dlg = qobject_cast<QDialog *>(w))
            {
                if (dlg->isVisible() && dlg->windowTitle() == QStringLiteral("Not supported yet"))
                {
                    sawNotSupportedDialog = true;
                    dlg->accept();
                }
            }
        }
    });
    dialogWatcher.start(10);

    btnRetrieve->click();
    QElapsedTimer timer;
    timer.start();
    while ((!paneProps.isEnabled() || !sawNotSupportedDialog) && timer.elapsed() < 5000)
    {
        QApplication::processEvents();
        QThread::msleep(5);
    }
    dialogWatcher.stop();
    require(paneProps.isEnabled(), "Retrieve statistics finished");
    require(sawNotSupportedDialog, "Not supported yet QDialog shown for non-TikTok social account");
    QApplication::processEvents();

    // Verify account stats updated
    require(accounts.data(accounts.index(0, TableAccounts::IND_FOLLOWERS)).toLongLong() == 1000,
            "account followers updated to 1000");
    require(accounts.data(accounts.index(0, TableAccounts::IND_VIEW)).toLongLong() == 500,
            "account views updated to 500");
    require(accounts.data(accounts.index(0, TableAccounts::IND_LIKES)).toLongLong() == 50,
            "account likes updated to 50");

    // Verify video matched and publication recorded
    const auto *videoRec = videos.recordFromId(videoId);
    require(videoRec != nullptr && videoRec->published, "video marked published");
    require(videoRec->publications.size() == 1, "1 publication attached to video");
    require(videoRec->publications[0].postUrl == post.postUrl, "publication URL matches");
    require(!videoRec->publications[0].snapshots.isEmpty(), "snapshot recorded on publication");

    // Verify post with code without '#' matches via extractShortCode and recordFromShortCode
    AbstractSocialAccount::AccountPostStatistics postNoHash;
    postNoHash.caption = QStringLiteral("Confidence without hash ") + codeWithoutHash + QStringLiteral(" #heels");
    require(AbstractSocialAccount::extractShortCode(postNoHash.caption) == shortCode,
            "extractShortCode matches caption with code without #");
    require(videos.recordFromShortCode(AbstractSocialAccount::extractShortCode(postNoHash.caption)) == videoRec,
            "recordFromShortCode maps extracted code without # to VideoRecord");

    // Verify TreeProperties columns
    const QModelIndex rowParent = propIdx;
    const int valRow = valIdx.row();
    require(props.data(props.index(valRow, TreeProperties::IND_VIDEO_COUNT, rowParent)).toInt() == 1,
            "IND_VIDEO_COUNT is 1");
    require(props.data(props.index(valRow, TreeProperties::IND_VIEWS, rowParent)).toLongLong() == 500,
            "IND_VIEWS is 500");
    require(props.data(props.index(valRow, TreeProperties::IND_LIKES, rowParent)).toLongLong() == 50,
            "IND_LIKES is 50");
    require(props.data(props.index(valRow, TreeProperties::IND_COMMENTS, rowParent)).toLongLong() == 10,
            "IND_COMMENTS is 10");
    require(props.data(props.index(valRow, TreeProperties::IND_SHARES, rowParent)).toLongLong() == 20,
            "IND_SHARES is 20");
    require(props.data(props.index(valRow, TreeProperties::IND_NORM_VIEWS, rowParent)).toString() == QStringLiteral("0.50"),
            "IND_NORM_VIEWS is 0.50 (500 / 1000)");
    require(props.data(props.index(valRow, TreeProperties::IND_ENGAGEMENT, rowParent)).toString() == QStringLiteral("16.0 %"),
            "IND_ENGAGEMENT is 16.0 % ((50+10+20)/500)");
    require(fakeSocial.lastKnownShortCodes.contains(shortCode),
            "knownShortCodes passed to fetchAccountVideoStatistics");
    require(QFileInfo::exists(root.filePath(QStringLiteral("logs/retrieve_statistics.log"))),
            "retrieve_statistics.log written in working directory logs/");
    require(!readFile(root.filePath(QStringLiteral("logs/retrieve_statistics.log"))).isEmpty(),
            "retrieve_statistics.log is non-empty");

    // 4. Test PaneStatistics ("Retrieve" button, TableVideoStatistics sorting by views,
    //    regenerated vs source image preview, 2-image horizontal merge, and shared stats columns)
    QTemporaryDir statsPaneDir;
    require(statsPaneDir.isValid(), "statsPaneDir valid");
    const QDir spDir(statsPaneDir.path());

    // Create solid-color test images
    auto saveSolidImage = [](const QString &path, const QColor &color, int w = 64, int h = 64) {
        QImage img(w, h, QImage::Format_ARGB32);
        img.fill(color);
        require(img.save(path), "save test image");
    };
    const QString srcImg1 = spDir.filePath(QStringLiteral("src1_red.png"));
    const QString regenImg1 = spDir.filePath(QStringLiteral("regen1_green.png"));
    const QString src2Left = spDir.filePath(QStringLiteral("src2_blue.png"));
    const QString src2Right = spDir.filePath(QStringLiteral("src2_yellow.png"));
    saveSolidImage(srcImg1, QColor(220, 20, 20));
    saveSolidImage(regenImg1, QColor(20, 200, 40));
    saveSolidImage(src2Left, QColor(20, 40, 220));
    saveSolidImage(src2Right, QColor(240, 220, 20));

    TableAccounts spAccounts(spDir.path());
    TableVideos spVideos(spDir.path());
    TableProjects spProjects(spDir.path());

    // Project 1: 1 source image + regenerated image in generation temp folder
    const int projRow1 = spProjects.addProject(srcImg1, QString{}, QStringLiteral("Single Source Project"), QString{});
    const QUuid projId1 = spProjects.projectId(projRow1);
    const QUuid vidId1 = spVideos.addVideo({}, {}, QStringLiteral("original"), projId1);
    const QString code1 = spVideos.recordFromId(vidId1)->shortCode;
    const QDir tempDir1 = spProjects.generationTempDir(projRow1, code1);
    QFile::copy(regenImg1, tempDir1.filePath(QStringLiteral("generation_source.png")));

    // Project 2: 2 source images (merged horizontally in preview)
    const int projRow2 = spProjects.addProject(src2Left, src2Right, QStringLiteral("Two Sources Project"), QString{});
    const QUuid projId2 = spProjects.projectId(projRow2);
    const QUuid vidId2 = spVideos.addVideo({}, {}, QStringLiteral("original"), projId2);
    const QString code2 = spVideos.recordFromId(vidId2)->shortCode;

    // Project 3: unpublished / unlocated video (must not appear in TableVideoStatistics)
    const int projRow3 = spProjects.addMultiVideoProject(QStringLiteral("Unlocated Multi Project"));
    const QUuid projId3 = spProjects.projectId(projRow3);
    spVideos.addVideo({}, {}, QStringLiteral("original"), projId3);

    spAccounts.addAccount();
    spAccounts.setData(spAccounts.index(0, TableAccounts::IND_TYPE), QStringLiteral("TestSocial"));
    spAccounts.setData(spAccounts.index(0, TableAccounts::IND_URL), QStringLiteral("https://example.com/@brand"));

    AbstractSocialAccount::AccountPostStatistics post1;
    post1.postUrl = QStringLiteral("https://example.com/@brand/video/v1");
    post1.shortCode = code1;
    post1.stats.views = 300;
    post1.stats.likes = 30;
    post1.stats.comments = 5;
    post1.stats.shares = 15;
    post1.publishDate = QDateTime::currentDateTimeUtc().addDays(-3);

    AbstractSocialAccount::AccountPostStatistics post2;
    post2.postUrl = QStringLiteral("https://example.com/@brand/video/v2");
    post2.shortCode = code2;
    post2.stats.views = 1200;
    post2.stats.likes = 180;
    post2.stats.comments = 20;
    post2.stats.shares = 40;
    post2.publishDate = QDateTime::currentDateTimeUtc().addDays(-1);

    fakeSocial.nextAccountVideosResult.followers = 1000;
    fakeSocial.nextAccountVideosResult.views = 1500;
    fakeSocial.nextAccountVideosResult.likes = 210;
    fakeSocial.nextAccountVideosResult.posts = {post1, post2};

    PaneStatistics paneStats(&spVideos, nullptr, &spAccounts, &spProjects);
    auto *btnStatsRetrieve = paneStats.findChild<QPushButton *>(QStringLiteral("buttonRetrieve"));
    auto *tableViewStats = paneStats.findChild<QTableView *>(QStringLiteral("tableViewStatistics"));
    require(btnStatsRetrieve != nullptr, "buttonRetrieve exists in PaneStatistics");
    require(btnStatsRetrieve->text() == QStringLiteral("Retrieve"), "top-left button text is Retrieve");
    require(tableViewStats != nullptr, "tableViewStatistics exists in PaneStatistics");
    TableVideoStatistics *statsModel = paneStats.statisticsModel();
    require(statsModel != nullptr && tableViewStats->model() == statsModel,
            "tableViewStatistics uses TableVideoStatistics model");
    require(statsModel->rowCount() == 0, "no rows before statistics are retrieved");

    // Verify shared statistics headers match between TreeProperties and TableVideoStatistics
    for (int sc = 0; sc < SocialStatistics::columnCount(); ++sc)
    {
        require(statsModel->headerData(TableVideoStatistics::IND_FIRST_STAT + sc, Qt::Horizontal).toString()
                == props.headerData(TreeProperties::IND_FIRST_STAT + sc, Qt::Horizontal).toString(),
                "statistics column headers match between PaneStatistics and PaneProperties");
    }

    btnStatsRetrieve->click();
    timer.restart();
    while ((statsModel->rowCount() < 2 || !paneStats.isEnabled()) && timer.elapsed() < 5000)
    {
        QApplication::processEvents();
        QThread::msleep(5);
    }
    require(paneStats.isEnabled(), "PaneStatistics Retrieve finished");
    require(statsModel->rowCount() == 2, "only the 2 published & located videos are listed");

    // Sorted by views descending: row 0 is vidId2 (1200 views), row 1 is vidId1 (300 views)
    require(statsModel->videoIdAt(0) == vidId2, "row 0 is highest-views video (1200 views)");
    require(statsModel->videoIdAt(1) == vidId1, "row 1 is second video (300 views)");

    // Check row 0 (2 source images merged horizontally)
    require(statsModel->data(statsModel->index(0, 0), TableVideoStatistics::RolePreviewImageCount).toInt() == 2,
            "row 0 uses 2 source images");
    const QPixmap preview0 = statsModel->previewPixmapAt(0);
    require(!preview0.isNull(), "row 0 preview pixmap is valid");
    require(preview0.width() == 64 + TableVideoStatistics::PREVIEW_MERGE_GAP + 64,
            "row 0 preview merges 2 images horizontally");
    require(preview0.height() == 64, "row 0 preview height is 64");
    require(statsModel->data(statsModel->index(0, TableVideoStatistics::IND_NAME)).toString()
            == QStringLiteral("Two Sources Project (%1)").arg(code2),
            "row 0 Name column");
    require(statsModel->data(statsModel->index(0, TableVideoStatistics::IND_TYPE)).toString()
            == QStringLiteral("Single"),
            "row 0 Video type column");
    require(!statsModel->data(statsModel->index(0, TableVideoStatistics::IND_CREATED)).toString().isEmpty(),
            "row 0 Created column");
    require(statsModel->data(statsModel->index(0, TableVideoStatistics::IND_VIEWS)).toLongLong() == 1200,
            "row 0 Views == 1200");
    require(statsModel->data(statsModel->index(0, TableVideoStatistics::IND_LIKES)).toLongLong() == 180,
            "row 0 Likes == 180");
    require(statsModel->data(statsModel->index(0, TableVideoStatistics::IND_COMMENTS)).toLongLong() == 20,
            "row 0 Comments == 20");
    require(statsModel->data(statsModel->index(0, TableVideoStatistics::IND_SHARES)).toLongLong() == 40,
            "row 0 Shares == 40");
    require(statsModel->data(statsModel->index(0, TableVideoStatistics::IND_NORM_VIEWS)).toString()
            == QStringLiteral("1.20"),
            "row 0 Views/Follower == 1.20");
    require(statsModel->data(statsModel->index(0, TableVideoStatistics::IND_ENGAGEMENT)).toString()
            == QStringLiteral("20.0 %"),
            "row 0 Engagement == 20.0 %");

    // Check row 1 (regenerated image preferred over source image)
    require(statsModel->data(statsModel->index(1, 0), TableVideoStatistics::RolePreviewImageCount).toInt() == 1,
            "row 1 uses 1 image");
    const QStringList paths1 = statsModel->previewImagePathsAt(1);
    require(paths1.size() == 1 && paths1.first().endsWith(QStringLiteral("generation_source.png")),
            "row 1 prefers regenerated image over source image");
    const QPixmap preview1 = statsModel->previewPixmapAt(1);
    require(!preview1.isNull() && preview1.width() == 64 && preview1.height() == 64,
            "row 1 preview is single 64x64 image");
    const QColor centerColor = preview1.toImage().pixelColor(32, 32);
    require(centerColor.green() > 150 && centerColor.red() < 60,
            "row 1 preview pixel color comes from green regenerated image, not red source image");
}

static void checkLastUpdateColumn(const QDir &root)
{
    // 1. isRecentDate tests
    const QDateTime now = QDateTime::currentDateTimeUtc();
    require(TableProjects::isRecentDate(now), "now is recent");
    require(TableProjects::isRecentDate(now.addDays(-1)), "1 day ago is recent");
    require(TableProjects::isRecentDate(now.addDays(-2)), "2 days ago is recent");
    require(TableProjects::isRecentDate(now.addSecs(-2 * 86400 - 3600)), "2.5 days ago is recent");
    require(!TableProjects::isRecentDate(now.addDays(-4)), "4 days ago is not recent");
    require(!TableProjects::isRecentDate(now.addDays(-30)), "30 days ago is not recent");
    require(!TableProjects::isRecentDate(QDateTime{}), "invalid date is not recent");

    // 2. TableProjects and TableVideos integration
    const QDir testDir(root.filePath("test_last_update"));
    testDir.mkpath(".");
    TableVideos testVideos(testDir.path());
    TableProjects testProjects(testDir.path());
    testProjects.setVideosModel(&testVideos);

    // Empty project without any videos
    const int projRow1 = testProjects.addProject({}, {}, "Empty Project", {});
    const QUuid projId1 = testProjects.projectId(projRow1);
    require(testProjects.lastVideoDate(projRow1).isNull(), "empty project has no video date");
    require(testProjects.data(testProjects.index(projRow1, TableProjects::IND_LAST_UPDATE), Qt::DisplayRole).toString().isEmpty(),
            "empty project has empty display date");
    require(!testProjects.data(testProjects.index(projRow1, TableProjects::IND_LAST_UPDATE), Qt::BackgroundRole).isValid(),
            "empty project has no background color");

    // Project with recently generated video (< 3 days)
    const int projRow2 = testProjects.addProject({}, {}, "Recent Video Project", {});
    const QUuid projId2 = testProjects.projectId(projRow2);
    const QUuid vidRecent = testVideos.addVideo({}, {}, "original", projId2);
    const QString recentCode = testVideos.recordFromId(vidRecent)->shortCode;
    const QDir recentDir = testProjects.generationDir(projRow2, recentCode);
    writeFile(recentDir.filePath("video.mp4"), "dummy video");

    require(testProjects.lastVideoDate(projRow2).isValid(), "recent video date is valid");
    require(!testProjects.data(testProjects.index(projRow2, TableProjects::IND_LAST_UPDATE), Qt::DisplayRole).toString().isEmpty(),
            "recent video has formatted display date");
    const QColor bgRecent = testProjects.data(testProjects.index(projRow2, TableProjects::IND_LAST_UPDATE), Qt::BackgroundRole).value<QColor>();
    require(bgRecent.isValid() && bgRecent.green() > bgRecent.red() && bgRecent.green() > bgRecent.blue(),
            "recent video date is highlighted in green");
    require(bgRecent == TableProjects::COLOR_RECENT_BG, "recent video background matches COLOR_RECENT_BG");
    const QColor fgRecent = testProjects.data(testProjects.index(projRow2, TableProjects::IND_LAST_UPDATE), Qt::ForegroundRole).value<QColor>();
    require(fgRecent == TableProjects::COLOR_RECENT_FG, "recent video foreground matches COLOR_RECENT_FG");

    // Project with old video (> 3 days old)
    const int projRow3 = testProjects.addProject({}, {}, "Old Video Project", {});
    const QUuid projId3 = testProjects.projectId(projRow3);
    const QUuid vidOld = testVideos.addVideo({}, {}, "original", projId3);
    const QString oldCode = testVideos.recordFromId(vidOld)->shortCode;
    const QDir oldDir = testProjects.generationDir(projRow3, oldCode);
    writeFile(oldDir.filePath("video.mp4"), "dummy video");

    // Artificially age the old video record by rewriting videos.json
    {
        QFile vFile(testDir.filePath("videos.json"));
        require(vFile.open(QIODevice::ReadOnly), "open videos.json");
        auto doc = QJsonDocument::fromJson(vFile.readAll());
        vFile.close();
        auto rootObj = doc.object();
        auto arr = rootObj["videos"].toArray();
        for (int i = 0; i < arr.size(); ++i)
        {
            auto obj = arr[i].toObject();
            if (obj["id"].toString() == vidOld.toString(QUuid::WithoutBraces))
            {
                obj["generatedDate"] = now.addDays(-10).toString(Qt::ISODate);
                arr[i] = obj;
            }
        }
        rootObj["videos"] = arr;
        doc.setObject(rootObj);
        require(vFile.open(QIODevice::WriteOnly), "write aged videos.json");
        vFile.write(doc.toJson());
        vFile.close();
    }
    // Reload testVideos from disk
    TableVideos reloadedVideos(testDir.path());
    testProjects.setVideosModel(&reloadedVideos);

    require(testProjects.lastVideoDate(projRow3).isValid(), "old video date is valid");
    require(!TableProjects::isRecentDate(testProjects.lastVideoDate(projRow3)), "old video date is not recent");
    require(!testProjects.data(testProjects.index(projRow3, TableProjects::IND_LAST_UPDATE), Qt::DisplayRole).toString().isEmpty(),
            "old video has formatted display date");
    require(!testProjects.data(testProjects.index(projRow3, TableProjects::IND_LAST_UPDATE), Qt::BackgroundRole).isValid(),
            "old video date is not highlighted in green");

    // Simulate "generate again video of old folder":
    // Adding a new video today to the old project row 3
    const QUuid vidNewForOld = reloadedVideos.addVideo({}, {}, "original", projId3);
    const QString newCode = reloadedVideos.recordFromId(vidNewForOld)->shortCode;
    const QDir newGenDir = testProjects.generationDir(projRow3, newCode);
    writeFile(newGenDir.filePath("take2.mp4"), "new video in old folder");

    require(testProjects.lastVideoDate(projRow3).isValid(), "new video in old folder has valid date");
    require(TableProjects::isRecentDate(testProjects.lastVideoDate(projRow3)), "new video in old folder is recent");
    const QColor bgOldNowRecent = testProjects.data(testProjects.index(projRow3, TableProjects::IND_LAST_UPDATE), Qt::BackgroundRole).value<QColor>();
    require(bgOldNowRecent.isValid() && bgOldNowRecent.green() > bgOldNowRecent.red(),
            "old folder with new video turns green");
}

void checkResearch(const QDir &root);
void checkVideoStoryTemplates(const QDir &root);
void checkWorld3dWorkflow(const QDir &root);

static void checkMultiGeneratorRoutingAndFlow(const QDir &root)
{
    // 1. Google Flow backend is auto-registered via DECLARE_VIDEO_GENERATOR (Recorder pattern)
    const auto &allGens = AbstractVideoGenerator::ALL_VIDEO_GENERATORS();
    require(allGens.contains(QStringLiteral("gemini-browser")),
            "Gemini browser generator registered");
    require(allGens.contains(QStringLiteral("google-flow-browser")),
            "Google Flow browser generator registered");
    require(allGens.value(QStringLiteral("gemini-browser"))->defaultPriority()
                < allGens.value(QStringLiteral("google-flow-browser"))->defaultPriority(),
            "Gemini defaults to higher priority than Google Flow for sequential failover");
    const auto flowCaps = allGens.value(QStringLiteral("google-flow-browser"))->capabilities();
    require(flowCaps.supportsSubjectReferenceImages
                && flowCaps.supportsStartEndFrames
                && flowCaps.supportsStrictFirstFrameLock
                && flowCaps.supportsNativeContinuation
                && flowCaps.supportsTimelineExtensions
                && flowCaps.minDurationSec == 3
                && flowCaps.maxDurationSec == 15,
            "Google Flow declares full Capabilities (Ingredients, Start+End frames, strict Frame 0 lock, native Extend, 3-15s)");
    const auto geminiCaps = allGens.value(QStringLiteral("gemini-browser"))->capabilities();
    require(!geminiCaps.supportsStrictFirstFrameLock,
            "Gemini declares supportsStrictFirstFrameLock=false (visual guidance, not pixel-locked Frame 0)");
    require(AbstractVideoGenerator::imageInputModeFromString(
                AbstractVideoGenerator::imageInputModeToString(
                    AbstractVideoGenerator::ImageInputMode::SubjectReference))
                == AbstractVideoGenerator::ImageInputMode::SubjectReference
            && AbstractVideoGenerator::imageInputModeFromString(
                   AbstractVideoGenerator::imageInputModeToString(
                       AbstractVideoGenerator::ImageInputMode::StartAndEndFrames))
                   == AbstractVideoGenerator::ImageInputMode::StartAndEndFrames,
            "ImageInputMode round-trips cleanly through string serialization");

    // 2. Ponderation math + persistence in working directory (video_generation_settings.json)
    const QString settingsDirPath = root.filePath(QStringLiteral("routing_settings_test"));
    QDir{}.mkpath(settingsDirPath);
    {
        TableGenerationSettings settings(settingsDirPath);
        require(settings.routingMode() == TableGenerationSettings::RoutingMode::SequentialFailover,
                "Default routing mode is SequentialFailover");
        const QStringList pair{QStringLiteral("gemini-browser"), QStringLiteral("google-flow-browser")};

        // 80 and 80 -> ponderated to 50% / 50%
        settings.setUsageWeight(QStringLiteral("gemini-browser"), 80);
        settings.setUsageWeight(QStringLiteral("google-flow-browser"), 80);
        const auto equalShares = settings.effectivePercentages({}, pair);
        require(qAbs(equalShares.value(QStringLiteral("gemini-browser")) - 50.0) < 0.01
                    && qAbs(equalShares.value(QStringLiteral("google-flow-browser")) - 50.0) < 0.01,
                "Weights 80 and 80 ponderate to 50% / 50%");

        // 75 and 25 -> 75% / 25%
        settings.setUsageWeight(QStringLiteral("gemini-browser"), 75);
        settings.setUsageWeight(QStringLiteral("google-flow-browser"), 25);
        const auto skewedShares = settings.effectivePercentages({}, pair);
        require(qAbs(skewedShares.value(QStringLiteral("gemini-browser")) - 75.0) < 0.01
                    && qAbs(skewedShares.value(QStringLiteral("google-flow-browser")) - 25.0) < 0.01,
                "Weights 75 and 25 ponderate to 75% / 25%");

        // 0 disables one backend and gives 100% to the active backend
        settings.setUsageWeight(QStringLiteral("google-flow-browser"), 0);
        const auto singleShares = settings.effectivePercentages({}, pair);
        require(qAbs(singleShares.value(QStringLiteral("gemini-browser")) - 100.0) < 0.01
                    && qAbs(singleShares.value(QStringLiteral("google-flow-browser")) - 0.0) < 0.01,
                "Weight 0 disables Flow and ponderates Gemini to 100%");

        // Save 80 / 80 + WeightedSplit and verify reload from working directory
        settings.setRoutingMode(TableGenerationSettings::RoutingMode::WeightedSplit);
        settings.setUsageWeight(QStringLiteral("gemini-browser"), 80);
        settings.setUsageWeight(QStringLiteral("google-flow-browser"), 80);

        // Verify PaneSettings UI binds spinboxes, live effective share, and presets
        PaneSettings paneSettings(&settings);
        auto *comboMode = paneSettings.findChild<QComboBox *>(QStringLiteral("comboVideoRoutingMode"));
        auto *tableWeights = paneSettings.findChild<QTableWidget *>(QStringLiteral("tableVideoRoutingWeights"));
        auto *spinGemini = paneSettings.findChild<QSpinBox *>(QStringLiteral("spinVideoWeight_gemini-browser"));
        auto *spinFlow = paneSettings.findChild<QSpinBox *>(QStringLiteral("spinVideoWeight_google-flow-browser"));
        auto *btnFailover = paneSettings.findChild<QPushButton *>(QStringLiteral("btnPresetFailover"));
        auto *btnEqual = paneSettings.findChild<QPushButton *>(QStringLiteral("btnPresetEqualSplit"));
        require(comboMode && tableWeights && spinGemini && spinFlow && btnFailover && btnEqual,
                "PaneSettings exposes routing mode combo, per-generator weight table, and preset buttons");
        require(spinGemini->value() == 80 && spinFlow->value() == 80,
                "PaneSettings initializes spinboxes from TableGenerationSettings");

        // Click presets and verify updates
        btnFailover->click();
        QApplication::processEvents();
        require(settings.routingMode() == TableGenerationSettings::RoutingMode::SequentialFailover,
                "Failover preset switches routing mode to SequentialFailover");
        btnEqual->click();
        QApplication::processEvents();
        require(settings.routingMode() == TableGenerationSettings::RoutingMode::WeightedSplit,
                "Equal split preset switches routing mode to WeightedSplit");

        // Restore 80/80 weighted split for reload check
        spinGemini->setValue(80);
        spinFlow->setValue(80);
        QApplication::processEvents();
    }
    {
        TableGenerationSettings reloaded(settingsDirPath);
        require(reloaded.routingMode() == TableGenerationSettings::RoutingMode::WeightedSplit,
                "Reloaded routing mode matches saved WeightedSplit");
        require(reloaded.usageWeight(QStringLiteral("gemini-browser")) == 80
                    && reloaded.usageWeight(QStringLiteral("google-flow-browser")) == 80,
                "Reloaded per-generator weights match saved 80 / 80");
    }

    // 3. VideoGeneratorRouter unit checks with 2 fake registered backends
    class RoutingFakeGen final : public AbstractVideoGenerator
    {
    public:
        RoutingFakeGen(QString id, QString name, int prio)
            : m_id(std::move(id)), m_name(std::move(name)), m_prio(prio) {}
        QString getId() const override { return m_id; }
        QString getName() const override { return m_name; }
        int defaultPriority() const override { return m_prio; }
        int defaultUsageWeight() const override { return 100; }

        mutable int callCount = 0;
        mutable int quotaAfterSuccesses = -1;
        mutable int successes = 0;
        mutable QStringList seenChatModes;
        mutable QStringList seenImageCounts;
        QString color = QStringLiteral("red");

        QCoro::Task<Result> generate(const QString &prompt, const QStringList &images,
                                     const QString &outputDir, const QVariantMap &settings) const override
        {
            ++callCount;
            seenChatModes << settings.value(QStringLiteral("chatMode"), QStringLiteral("fresh")).toString();
            seenImageCounts << QString::number(images.size());
            co_await QCoro::sleepFor(std::chrono::milliseconds(10));
            Result res;
            if (quotaAfterSuccesses >= 0 && successes >= quotaAfterSuccesses)
            {
                res.quotaExceeded = true;
                res.retryable = false;
                res.errorMessage = QStringLiteral("%1 daily limit reached (quota exhausted).").arg(m_name);
                co_return res;
            }
            ++successes;
            QDir{}.mkpath(outputDir);
            const QString outPath = QDir{outputDir}.filePath(
                QStringLiteral("%1_take_%2.mp4").arg(m_id).arg(successes));
            const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
            if (!ffmpeg.isEmpty())
            {
                QProcess proc;
                proc.start(ffmpeg, {
                    QStringLiteral("-y"), QStringLiteral("-f"), QStringLiteral("lavfi"),
                    QStringLiteral("-i"), QStringLiteral("color=c=%1:s=160x288:d=1.0:r=15").arg(color),
                    QStringLiteral("-c:v"), QStringLiteral("libx264"), QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
                    outPath
                });
                proc.waitForFinished(10000);
            }
            if (!QFileInfo::exists(outPath))
            {
                writeFile(outPath, "fake-video-bytes");
            }
            writeFile(QDir{outputDir}.filePath(QStringLiteral("generation_prompt.txt")), prompt.toUtf8());
            res.videoPath = outPath;
            res.conversationUrl = QStringLiteral("https://example.test/%1/chat/%2").arg(m_id).arg(successes);
            res.promptSubmitted = true;
            co_return res;
        }

    private:
        QString m_id;
        QString m_name;
        int m_prio;
    };

    RoutingFakeGen genA(QStringLiteral("routing-primary"), QStringLiteral("Fake Gemini"), 10);
    RoutingFakeGen genB(QStringLiteral("routing-secondary"), QStringLiteral("Fake Flow"), 20);
    genA.color = QStringLiteral("red");
    genB.color = QStringLiteral("blue");
    AbstractVideoGenerator::Recorder regA(&genA);
    AbstractVideoGenerator::Recorder regB(&genB);
    const QStringList abPool{genA.getId(), genB.getId()};

    {
        QDir{}.mkpath(root.filePath(QStringLiteral("rt_unit")));
        TableGenerationSettings rtSettings(root.filePath(QStringLiteral("rt_unit")));

        // Sequential failover
        rtSettings.setRoutingMode(TableGenerationSettings::RoutingMode::SequentialFailover);
        rtSettings.setUsageWeight(genA.getId(), 100);
        rtSettings.setUsageWeight(genB.getId(), 100);
        auto rFailover = VideoGeneratorRouter::fromSettings(&rtSettings, abPool);
        require(rFailover.pickNext() == genA.getId() && rFailover.pickNext() == genA.getId(),
                "SequentialFailover stays on primary while available");
        require(rFailover.failOverFrom(genA.getId()) == genB.getId(),
                "SequentialFailover switches to secondary when primary hits quota");
        require(rFailover.failOverFrom(genB.getId()).isEmpty() && !rFailover.hasAvailable(),
                "SequentialFailover reports exhausted only after all backends hit quota");

        // Weighted 80 / 80 -> exact 50 / 50 + quota failover
        rtSettings.setRoutingMode(TableGenerationSettings::RoutingMode::WeightedSplit);
        rtSettings.setUsageWeight(genA.getId(), 80);
        rtSettings.setUsageWeight(genB.getId(), 80);
        auto rWeighted = VideoGeneratorRouter::fromSettings(&rtSettings, abPool);
        QStringList seq;
        for (int i = 0; i < 4; ++i) seq << rWeighted.pickNext();
        require(seq.count(genA.getId()) == 2 && seq.count(genB.getId()) == 2,
                "WeightedSplit 80/80 yields exact 50/50 split over 4 slots");
        require(rWeighted.failOverFrom(genA.getId()) == genB.getId()
                    && rWeighted.pickNext() == genB.getId(),
                "WeightedSplit routes 100% to remaining backend after primary hits quota");

        // Weighted 75 / 25 -> exact 3 / 1 over 4 slots
        rtSettings.setUsageWeight(genA.getId(), 75);
        rtSettings.setUsageWeight(genB.getId(), 25);
        auto rSkewed = VideoGeneratorRouter::fromSettings(&rtSettings, abPool);
        QStringList seqSkewed;
        for (int i = 0; i < 4; ++i) seqSkewed << rSkewed.pickNext();
        require(seqSkewed.count(genA.getId()) == 3 && seqSkewed.count(genB.getId()) == 1,
                "WeightedSplit 75/25 yields exact 3:1 split over 4 slots");
    }

    // 4. End-to-end Auto-Batch integration: Sequential failover + 50/50 Weighted split
    const QString cliScriptPath = root.filePath(QStringLiteral("routing_test_cli.py"));
    writeFile(cliScriptPath,
              "import os, sys, shutil\n"
              "prompt = sys.stdin.read()\n"
              "if 'generation_source.png' in prompt or 'starting frame' in prompt.lower():\n"
              "    src = os.path.join(os.getcwd(), 'my_product.png')\n"
              "    dst = os.path.join(os.getcwd(), 'generation_source.png')\n"
              "    if os.path.exists(src):\n"
              "        shutil.copyfile(src, dst)\n"
              "if 'femaleSaveable' in prompt:\n"
              "    print('{\"ok\": true, \"femaleSaveable\": true, \"fix\": \"\"}')\n"
              "elif '\"slots\"' in prompt or 'hookPool' in prompt:\n"
              "    print('{\"slots\": ['\n"
              "          '{\"hook\": \"Hook A\", \"description\": \"Desc A\", \"prompt\": \"Smooth editorial reveal of ruby heels.\", \"hookCategory\": \"editorial\"},'\n"
              "          '{\"hook\": \"Hook B\", \"description\": \"Desc B\", \"prompt\": \"Close-up sparkle pan on ruby heels.\", \"hookCategory\": \"editorial\"},'\n"
              "          '{\"hook\": \"Hook C\", \"description\": \"Desc C\", \"prompt\": \"Runway walk wearing ruby heels.\", \"hookCategory\": \"editorial\"},'\n"
              "          '{\"hook\": \"Hook D\", \"description\": \"Desc D\", \"prompt\": \"Boutique mirror showcase of ruby heels.\", \"hookCategory\": \"editorial\"}],'\n"
              "          ' \"hookPool\": [{\"hook\": \"Hook A\", \"description\": \"Desc A\"}]}')\n"
              "else:\n"
              "    print('{\"ok\": true, \"reason\": \"looks great\", \"causedByImage\": false}')\n");

    class MinimalAutoBatchCli final : public AbstractCli
    {
    public:
        QString scriptPath;
        QString getName() const override { return QStringLiteral("Routing Test CLI"); }
        QString getDescription() const override { return QStringLiteral("Offline routing test CLI"); }
        bool canGenSvg() const override { return false; }
        bool canGenImages() const override { return true; }
        bool canGenVideosFromText() const override { return false; }
        bool canGenVideoFromImages() const override { return false; }
        QString getExecutable() const override { return QStandardPaths::findExecutable(QStringLiteral("python3")); }
        QStringList promptArgs() const override { return {scriptPath}; }
    };

    MinimalAutoBatchCli testCli;
    testCli.scriptPath = cliScriptPath;
    const QString prodImg = root.filePath(QStringLiteral("routing_prod.png"));
    {
        QImage img(160, 288, QImage::Format_RGB32);
        img.fill(Qt::red);
        require(img.save(prodImg), "save routing test product image");
    }

    auto makeBatchSpec = [&](int gensPerProduct) {
        return QJsonObject{
            {QStringLiteral("accountId"), QStringLiteral("routing-acc")},
            {QStringLiteral("accountLabel"), QStringLiteral("TikTok · @routing.test")},
            {QStringLiteral("profile"), QJsonObject{
                {QStringLiteral("brands"), QJsonArray{QStringLiteral("Pradize")}},
                {QStringLiteral("categories"), QJsonArray{QStringLiteral("Heels")}}
            }},
            {QStringLiteral("products"), QJsonArray{
                QJsonObject{
                    {QStringLiteral("id"), QStringLiteral("rt-prod-1")},
                    {QStringLiteral("title"), QStringLiteral("Pradize Velvet Stiletto")},
                    {QStringLiteral("color"), QStringLiteral("Velvet")},
                    {QStringLiteral("brand"), QStringLiteral("Pradize")},
                    {QStringLiteral("categories"), QJsonArray{QStringLiteral("Heels")}},
                    {QStringLiteral("localImage"), prodImg}
                }
            }},
            {QStringLiteral("approvedReferences"), QJsonArray{}},
            {QStringLiteral("generationsPerProduct"), gensPerProduct},
            {QStringLiteral("includeImage"), false},
            {QStringLiteral("includeCarousel"), false},
            {QStringLiteral("includeVideo"), true},
            {QStringLiteral("videoGeneratorId"), QStringLiteral("auto")},
            {QStringLiteral("allowedVideoGenerators"), QJsonArray{genA.getId(), genB.getId()}},
            {QStringLiteral("suppressModalProgressDialog"), true}
        };
    };

    // Scenario A: Sequential Failover (primary hits quota after 1 video -> switches to secondary, completes all 3!)
    {
        QTemporaryDir workTmp;
        const QDir work(workTmp.path());
        const QString prevWd = WorkingDirectoryManager::instance()->workingDir().absolutePath();
        WorkingDirectoryManager::instance()->setWorkingDir(work);

        genA.callCount = 0; genA.successes = 0; genA.quotaAfterSuccesses = 1; genA.seenChatModes.clear();
        genB.callCount = 0; genB.successes = 0; genB.quotaAfterSuccesses = -1; genB.seenChatModes.clear();

        TreeProperties props(work.filePath("props.json"));
        const QModelIndex pIdx = props.addProperty(QStringLiteral("Setting"));
        props.addValue(pIdx, QStringLiteral("Boutique"), QStringLiteral("luxury boutique"));
        TreeProperties arch(work.filePath("arch.json"));
        TableVideos vids(work.path());
        TableGenerationSettings gSettings(work.path());
        gSettings.setRoutingMode(TableGenerationSettings::RoutingMode::SequentialFailover);
        gSettings.setUsageWeight(genA.getId(), 100);
        gSettings.setUsageWeight(genB.getId(), 100);
        PreferredHashtags hashtags(work.path());
        PromptLessons lessons(work.path());
        FavoriteHooks hooks(work.path());
        FavoriteVideoPrompts favPrompts(work.path());
        SavedPrompts saved(work.path());

        PaneGeneration genPane(&props, &arch, &vids, &gSettings, &hashtags,
                               &lessons, &hooks, &favPrompts, &saved);
        genPane.setAvailableClis({&testCli});

        require(genPane.startAutoBatch(makeBatchSpec(3)), "start sequential failover auto-batch");
        QElapsedTimer timer;
        timer.start();
        while (genPane.isAutoBatchRunning() && timer.elapsed() < 45000)
        {
            QApplication::processEvents();
            QThread::msleep(20);
        }
        require(!genPane.isAutoBatchRunning() && !genPane.hasPausedAutoBatch(),
                "Sequential failover batch finished without pausing on primary quota");
        require(vids.rowCount() == 3,
                "Sequential failover batch produced all 3 videos across primary + fallback");
        require(genA.successes == 1 && genB.successes >= 2,
                "Primary produced 1 video before quota, secondary picked up all remaining videos");

        if (!prevWd.isEmpty()) WorkingDirectoryManager::instance()->setWorkingDir(prevWd);
    }

    // Scenario B: Weighted 80 / 80 (50/50 split) across 4 slots
    {
        QTemporaryDir workTmp;
        const QDir work(workTmp.path());
        const QString prevWd = WorkingDirectoryManager::instance()->workingDir().absolutePath();
        WorkingDirectoryManager::instance()->setWorkingDir(work);

        genA.callCount = 0; genA.successes = 0; genA.quotaAfterSuccesses = -1; genA.seenChatModes.clear();
        genB.callCount = 0; genB.successes = 0; genB.quotaAfterSuccesses = -1; genB.seenChatModes.clear();

        TreeProperties props(work.filePath("props.json"));
        const QModelIndex pIdx = props.addProperty(QStringLiteral("Setting"));
        props.addValue(pIdx, QStringLiteral("Boutique"), QStringLiteral("luxury boutique"));
        TreeProperties arch(work.filePath("arch.json"));
        TableVideos vids(work.path());
        TableGenerationSettings gSettings(work.path());
        gSettings.setRoutingMode(TableGenerationSettings::RoutingMode::WeightedSplit);
        gSettings.setUsageWeight(genA.getId(), 80);
        gSettings.setUsageWeight(genB.getId(), 80);
        PreferredHashtags hashtags(work.path());
        PromptLessons lessons(work.path());
        FavoriteHooks hooks(work.path());
        FavoriteVideoPrompts favPrompts(work.path());
        SavedPrompts saved(work.path());

        PaneGeneration genPane(&props, &arch, &vids, &gSettings, &hashtags,
                               &lessons, &hooks, &favPrompts, &saved);
        genPane.setAvailableClis({&testCli});

        require(genPane.startAutoBatch(makeBatchSpec(4)), "start 50/50 weighted auto-batch");
        QElapsedTimer timer;
        timer.start();
        while (genPane.isAutoBatchRunning() && timer.elapsed() < 45000)
        {
            QApplication::processEvents();
            QThread::msleep(20);
        }
        require(!genPane.isAutoBatchRunning() && vids.rowCount() == 4,
                "50/50 weighted batch produced all 4 videos");
        int countA = 0, countB = 0;
        for (int r = 0; r < vids.rowCount(); ++r)
        {
            const auto *rec = vids.recordAt(r);
            const QDir gDir = genPane.projectsModel()->generationDir(0, rec->shortCode, false);
            const QJsonObject dna = QJsonDocument::fromJson(readFile(gDir.filePath("creative_dna.json"))).object();
            const QString usedGen = dna.value(QStringLiteral("videoGeneratorId")).toString();
            if (usedGen == genA.getId()) ++countA;
            else if (usedGen == genB.getId()) ++countB;
        }
        require(countA == 2 && countB == 2,
                "Weighted 80/80 auto-batch distributed 4 videos 50/50 (2 primary + 2 secondary) and recorded videoGeneratorId in creative_dna.json");

        if (!prevWd.isEmpty()) WorkingDirectoryManager::instance()->setWorkingDir(prevWd);
    }

    std::cout << "Multi-generator routing, ponderation, Google Flow registration, and failover checks passed.\n";
}

static void checkStartFrameContinuityAndCardSuppression(const QDir &root)
{
    class CapFakeGen final : public AbstractVideoGenerator
    {
    public:
        CapFakeGen(QString id, QString name, bool strictLock)
            : m_id(std::move(id)), m_name(std::move(name)), m_strictLock(strictLock) {}
        QString getId() const override { return m_id; }
        QString getName() const override { return m_name; }
        Capabilities capabilities() const override
        {
            Capabilities c;
            c.supportsSubjectReferenceImages = true;
            c.supportsStartEndFrames = m_strictLock;
            c.supportsStrictFirstFrameLock = m_strictLock;
            return c;
        }
        mutable QStringList seenPrompts;
        QCoro::Task<Result> generate(const QString &prompt, const QStringList &images,
                                     const QString &outputDir, const QVariantMap &settings) const override
        {
            Q_UNUSED(images);
            Q_UNUSED(settings);
            seenPrompts << prompt;
            co_await QCoro::sleepFor(std::chrono::milliseconds(10));
            Result res;
            QDir{}.mkpath(outputDir);
            const QString outPath = QDir(outputDir).filePath(
                QStringLiteral("%1_%2.mp4").arg(m_id).arg(seenPrompts.size()));
            const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
            if (!ffmpeg.isEmpty())
            {
                QProcess proc;
                proc.start(ffmpeg, {
                    QStringLiteral("-y"), QStringLiteral("-f"), QStringLiteral("lavfi"),
                    QStringLiteral("-i"), QStringLiteral("color=c=green:s=160x288:d=2.0:r=15"),
                    QStringLiteral("-c:v"), QStringLiteral("libx264"), QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
                    outPath
                });
                proc.waitForFinished(10000);
            }
            res.videoPath = outPath;
            res.promptSubmitted = true;
            co_return res;
        }
    private:
        QString m_id;
        QString m_name;
        bool m_strictLock = false;
    };

    CapFakeGen softGen(QStringLiteral("test-soft-frame0-gen"), QStringLiteral("Soft Frame0 Gen"), false);
    CapFakeGen strictGen(QStringLiteral("test-strict-frame0-gen"), QStringLiteral("Strict Frame0 Gen"), true);
    AbstractVideoGenerator::Recorder recSoft(&softGen);
    AbstractVideoGenerator::Recorder recStrict(&strictGen);

    const QString logFile = root.filePath(QStringLiteral("qa_spy_prompts.jsonl"));
    const QString rejectOnceFlag = root.filePath(QStringLiteral("qa_reject_once.flag"));
    const QString spyScriptPath = root.filePath(QStringLiteral("qa_spy_cli.py"));
    writeFile(spyScriptPath,
              "import json, os, re, shutil, sys\n"
              "prompt = sys.stdin.read()\n"
              "log_path = " + QJsonDocument(QJsonArray{logFile}).toJson(QJsonDocument::Compact).mid(1).chopped(1) + "\n"
              "flag_path = " + QJsonDocument(QJsonArray{rejectOnceFlag}).toJson(QJsonDocument::Compact).mid(1).chopped(1) + "\n"
              "with open(log_path, 'a', encoding='utf-8') as lf:\n"
              "    lf.write(json.dumps({'cwd': os.getcwd(), 'prompt': prompt}) + '\\n')\n"
              "m = re.search(r\"as exactly(?::\\s*|\\s+')([^'\\s.]+\\.png)\", prompt)\n"
              "if m:\n"
              "    dst = os.path.join(os.getcwd(), m.group(1))\n"
              "    src = None\n"
              "    for fn in ('my_product.png', 'my_product.jpg', 'upgrade_step_2.png', 'upgrade_step_1.png', 'carousel_prod_2.png'):\n"
              "        cand = os.path.join(os.getcwd(), fn)\n"
              "        if os.path.exists(cand):\n"
              "            src = cand\n"
              "            break\n"
              "    if not src:\n"
              "        for fn in sorted(os.listdir(os.getcwd())):\n"
              "            if fn.endswith(('.png', '.jpg')) and fn != m.group(1):\n"
              "                src = os.path.join(os.getcwd(), fn)\n"
              "                break\n"
              "    if src and not os.path.exists(dst):\n"
              "        shutil.copyfile(src, dst)\n"
              "    print(m.group(1))\n"
              "elif 'femaleSaveable' in prompt:\n"
              "    print('{\"ok\": true, \"femaleSaveable\": true, \"fix\": \"\"}')\n"
              "elif '\"slots\"' in prompt or 'auto_plan.json' in prompt:\n"
              "    plan = {\n"
              "        'slots': [{'slot': 0, 'seasonalClash': False, 'seasonalClashReason': '',\n"
              "                   'prompt': 'Generate a video: The single woman in charcoal trousers and wool coat pivots smoothly to show her glossy burgundy heels.',\n"
              "                   'step2Prompt': '', 'hook': '3-color winter workwear rule',\n"
              "                   'description': 'Work heels for women elevate winter neutrals. #shoes #workwear',\n"
              "                   'hookCategory': 'transformation', 'comparisonAxis': 'outfit_pairing', 'comparisonPair': ''}],\n"
              "        'hooks': [{'hook': '3-color winter workwear rule', 'description': 'Work heels for women. #shoes'}]\n"
              "    }\n"
              "    with open(os.path.join(os.getcwd(), 'auto_plan.json'), 'w', encoding='utf-8') as pf:\n"
              "        json.dump(plan, pf)\n"
              "    print('done')\n"
              "elif 'frames_check/' in prompt:\n"
              "    if os.path.exists(flag_path):\n"
              "        os.remove(flag_path)\n"
              "        print(json.dumps({'ok': False, 'reason': 'Replaced 1 woman in workwear with 2 women in evening dresses', 'cause': 'prompt', 'improvedPrompt': 'Smoothly animate only the single woman in charcoal trousers and wool coat.'}))\n"
              "    else:\n"
              "        print('{\"ok\": true, \"reason\": \"matches source frame cleanly\"}')\n"
              "else:\n"
              "    print('{\"ok\": true}')\n");

    class QaSpyCli final : public AbstractCli
    {
    public:
        QString scriptPath;
        QString getName() const override { return QStringLiteral("QA Spy CLI"); }
        QString getDescription() const override { return QStringLiteral("Logs prompts for QA/planning checks"); }
        bool canGenSvg() const override { return false; }
        bool canGenImages() const override { return true; }
        bool canGenVideosFromText() const override { return false; }
        bool canGenVideoFromImages() const override { return false; }
        QString getExecutable() const override { return QStandardPaths::findExecutable(QStringLiteral("python3")); }
        QStringList promptArgs() const override { return {scriptPath}; }
    };

    QaSpyCli spyCli;
    spyCli.scriptPath = spyScriptPath;

    auto readLoggedPrompts = [&]() -> QStringList {
        QStringList out;
        for (const QByteArray &line : readFile(logFile).split('\n'))
        {
            if (line.trimmed().isEmpty()) continue;
            out << QJsonDocument::fromJson(line).object().value(QStringLiteral("prompt")).toString();
        }
        return out;
    };

    // 1. VideoGenerationWorkflow QA check: non-pixel-locked backend (Gemini-like) + strictStartFrameContinuity
    {
        QFile::remove(logFile);
        writeFile(rejectOnceFlag, "1");
        const QString wfDir = root.filePath(QStringLiteral("wf_qa_soft_check"));
        QDir{}.mkpath(wfDir);
        const QString srcImg = QDir(wfDir).filePath(QStringLiteral("generation_source.png"));
        QImage img(160, 288, QImage::Format_RGB32);
        img.fill(Qt::darkGray);
        require(img.save(srcImg), "save wf_qa_soft_check generation_source.png");

        VideoGenerationWorkflow::Request req;
        req.generatorId = softGen.getId();
        req.prompt = QStringLiteral("Generate a video: Both women pivot in slit midi dresses.");
        req.imagePath = srcImg;
        req.imageInputMode = AbstractVideoGenerator::ImageInputMode::ComposedStartFrame;
        req.strictStartFrameContinuity = true;
        req.outputDir = wfDir;
        req.contextSummary = QStringLiteral("Dark burgundy heels — 3-color winter rule");
        req.videoFormatLabel = QStringLiteral("vertical (9:16)");
        req.decisionCli = &spyCli;
        req.imageCli = &spyCli;

        VideoGenerationWorkflow wf;
        bool done = false;
        QString outVideo;
        QObject::connect(&wf, &VideoGenerationWorkflow::finished, [&](const QString &vp, const QString &) {
            outVideo = vp;
            done = true;
        });
        wf.start(req);
        QElapsedTimer t;
        t.start();
        while (!done && t.elapsed() < 30000)
        {
            QApplication::processEvents();
            QThread::msleep(20);
        }
        require(done && !outVideo.isEmpty(), "soft-lock workflow completes after QA prompt rewrite");
        require(softGen.seenPrompts.size() == 2, "QA rejection triggers retry with rewritten prompt");
        require(softGen.seenPrompts[1].startsWith(QStringLiteral("Generate a video: Smoothly animate only the single woman")),
                "QA rewritten prompt gets imperative video prefix ensured");

        const QStringList prompts = readLoggedPrompts();
        require(!prompts.isEmpty(), "spy CLI logged QA prompts");
        const QString &qaPrompt = prompts.first();
        require(qaPrompt.contains(QStringLiteral("'generation_source.png'")),
                "QA critic prompt explicitly passes generation_source.png for side-by-side inspection");
        require(qaPrompt.contains(QStringLiteral("VISUAL STARTING-FRAME REFERENCE"))
                    && !qaPrompt.contains(QStringLiteral("PIXEL-LOCKED FIRST FRAME")),
                "non-pixel-locked backend does NOT falsely claim PIXEL-LOCKED FIRST FRAME");
        require(qaPrompt.contains(QStringLiteral("CRITICAL CONTINUITY REQUIREMENT")),
                "strictStartFrameContinuity adds critical continuity requirement to QA prompt");
    }

    // 2. VideoGenerationWorkflow QA check: pixel-locked backend (Google Flow-like)
    {
        QFile::remove(logFile);
        QFile::remove(rejectOnceFlag);
        const QString wfDir = root.filePath(QStringLiteral("wf_qa_strict_check"));
        QDir{}.mkpath(wfDir);
        const QString srcImg = QDir(wfDir).filePath(QStringLiteral("generation_source.png"));
        QImage img(160, 288, QImage::Format_RGB32);
        img.fill(Qt::darkRed);
        require(img.save(srcImg), "save wf_qa_strict_check generation_source.png");

        VideoGenerationWorkflow::Request req;
        req.generatorId = strictGen.getId();
        req.prompt = QStringLiteral("Generate a video: Smoothly animate the single woman.");
        req.imagePath = srcImg;
        req.imageInputMode = AbstractVideoGenerator::ImageInputMode::ComposedStartFrame;
        req.strictStartFrameContinuity = false;
        req.outputDir = wfDir;
        req.contextSummary = QStringLiteral("Dark burgundy heels");
        req.videoFormatLabel = QStringLiteral("vertical (9:16)");
        req.decisionCli = &spyCli;
        req.imageCli = &spyCli;

        VideoGenerationWorkflow wf;
        bool done = false;
        QObject::connect(&wf, &VideoGenerationWorkflow::finished, [&](const QString &, const QString &) {
            done = true;
        });
        wf.start(req);
        QElapsedTimer t;
        t.start();
        while (!done && t.elapsed() < 30000)
        {
            QApplication::processEvents();
            QThread::msleep(20);
        }
        require(done, "strict-lock workflow completes");
        const QStringList prompts = readLoggedPrompts();
        require(!prompts.isEmpty(), "spy CLI logged strict-lock QA prompt");
        require(prompts.first().contains(QStringLiteral("'generation_source.png'"))
                    && prompts.first().contains(QStringLiteral("PIXEL-LOCKED FIRST FRAME"))
                    && !prompts.first().contains(QStringLiteral("CRITICAL CONTINUITY REQUIREMENT")),
                "pixel-locked backend uses PIXEL-LOCKED FIRST FRAME with generation_source.png");
    }

    // 2b. VideoGenerationWorkflow automatic Grok policy-block takeover after 3 rejections
    //     (plus graceful return to primary backend if Grok takeover hits weekly quota)
    {
        class PolicyBlockingFakeGen final : public AbstractVideoGenerator
        {
        public:
            PolicyBlockingFakeGen(QString id, QString name, int rejectCount)
                : m_id(std::move(id)), m_name(std::move(name)), m_rejectCount(rejectCount) {}
            QString getId() const override { return m_id; }
            QString getName() const override { return m_name; }
            mutable int calls = 0;
            QCoro::Task<Result> generate(const QString &, const QStringList &,
                                         const QString &outputDir, const QVariantMap &) const override
            {
                ++calls;
                co_await QCoro::sleepFor(std::chrono::milliseconds(5));
                Result res;
                res.promptSubmitted = true;
                if (calls <= m_rejectCount)
                {
                    res.rejected = true;
                    res.retryable = true;
                    res.errorMessage = QStringLiteral("Google Flow refused the prompt (prominent person).");
                    co_return res;
                }
                QDir{}.mkpath(outputDir);
                const QString outPath = QDir(outputDir).filePath(QStringLiteral("primary_ok_%1.mp4").arg(calls));
                const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
                if (!ffmpeg.isEmpty())
                {
                    QProcess proc;
                    proc.start(ffmpeg, {
                        QStringLiteral("-y"), QStringLiteral("-f"), QStringLiteral("lavfi"),
                        QStringLiteral("-i"), QStringLiteral("color=c=blue:s=160x288:d=2.0:r=15"),
                        QStringLiteral("-c:v"), QStringLiteral("libx264"), QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
                        outPath
                    });
                    proc.waitForFinished(10000);
                }
                res.videoPath = outPath;
                co_return res;
            }
        private:
            QString m_id;
            QString m_name;
            int m_rejectCount = 0;
        };

        class QuotaMockGrokGen final : public AbstractVideoGenerator
        {
        public:
            QString getId() const override { return QStringLiteral("test-mock-grok-quota"); }
            QString getName() const override { return QStringLiteral("Mock Grok Quota"); }
            mutable int calls = 0;
            QCoro::Task<Result> generate(const QString &, const QStringList &,
                                         const QString &, const QVariantMap &) const override
            {
                ++calls;
                co_await QCoro::sleepFor(std::chrono::milliseconds(5));
                Result res;
                res.quotaExceeded = true;
                res.retryable = false;
                res.errorMessage = QStringLiteral("Grok weekly quota reached.");
                co_return res;
            }
        };

        PolicyBlockingFakeGen blockedPrimary(QStringLiteral("test-blocked-flow"), QStringLiteral("Blocked Flow"), 99);
        CapFakeGen mockGrokOk(QStringLiteral("test-mock-grok-ok"), QStringLiteral("Mock Grok OK"), false);
        AbstractVideoGenerator::Recorder recBlk(&blockedPrimary);
        AbstractVideoGenerator::Recorder recGrokOk(&mockGrokOk);

        const QString tkDir = root.filePath(QStringLiteral("wf_grok_takeover_ok"));
        QDir{}.mkpath(tkDir);
        const QString tkImg = QDir(tkDir).filePath(QStringLiteral("generation_source.png"));
        QImage(160, 288, QImage::Format_RGB32).save(tkImg, "PNG");

        VideoGenerationWorkflow::Request tkReq;
        tkReq.generatorId = blockedPrimary.getId();
        tkReq.policyFallbackGeneratorId = mockGrokOk.getId();
        tkReq.policyFallbackAfterRejections = 3;
        tkReq.prompt = QStringLiteral("Generate a video: Woman walks confidently forward in heels.");
        tkReq.imagePath = tkImg;
        tkReq.outputDir = tkDir;
        tkReq.contextSummary = QStringLiteral("Heels walk");
        tkReq.videoFormatLabel = QStringLiteral("vertical (9:16)");
        tkReq.decisionCli = &spyCli;
        tkReq.imageCli = &spyCli;

        VideoGenerationWorkflow tkWf;
        bool tkDone = false;
        QString tkVideo;
        QObject::connect(&tkWf, &VideoGenerationWorkflow::finished, [&](const QString &vp, const QString &) {
            tkVideo = vp;
            tkDone = true;
        });
        tkWf.start(tkReq);
        QElapsedTimer tkTimer;
        tkTimer.start();
        while (!tkDone && tkTimer.elapsed() < 30000)
        {
            QApplication::processEvents();
            QThread::msleep(20);
        }
        require(tkDone && !tkVideo.isEmpty() && blockedPrimary.calls == 3
                    && mockGrokOk.seenPrompts.size() == 1
                    && tkWf.usedGeneratorId() == mockGrokOk.getId(),
                "VideoGenerationWorkflow triggers automatic Grok takeover after exactly 3 policy blocks and succeeds");

        // Now verify: if Grok takeover hits Grok's weekly quota, workflow does NOT falsely abort primary backend
        PolicyBlockingFakeGen recoverPrimary(QStringLiteral("test-recover-flow"), QStringLiteral("Recover Flow"), 3);
        QuotaMockGrokGen mockGrokQuota;
        AbstractVideoGenerator::Recorder recRec(&recoverPrimary);
        AbstractVideoGenerator::Recorder recGrokQ(&mockGrokQuota);

        const QString tkQDir = root.filePath(QStringLiteral("wf_grok_takeover_quota"));
        QDir{}.mkpath(tkQDir);
        VideoGenerationWorkflow::Request tkQReq = tkReq;
        tkQReq.generatorId = recoverPrimary.getId();
        tkQReq.policyFallbackGeneratorId = mockGrokQuota.getId();
        tkQReq.outputDir = tkQDir;

        VideoGenerationWorkflow tkQWf;
        bool tkQDone = false;
        QString tkQVideo;
        QObject::connect(&tkQWf, &VideoGenerationWorkflow::finished, [&](const QString &vp, const QString &) {
            tkQVideo = vp;
            tkQDone = true;
        });
        tkQWf.start(tkQReq);
        tkTimer.restart();
        while (!tkQDone && tkTimer.elapsed() < 30000)
        {
            QApplication::processEvents();
            QThread::msleep(20);
        }
        require(tkQDone && !tkQVideo.isEmpty() && mockGrokQuota.calls == 1
                    && !tkQWf.quotaExceeded() && recoverPrimary.calls >= 4
                    && tkQWf.usedGeneratorId() == recoverPrimary.getId(),
                "When Grok takeover hits weekly quota, workflow returns cleanly to primary backend without false quota abort");

        // 2c. ImageGeneratorCli policy-retry fallback after N failures (default 3) + Grok stdout path recovery
        {
            const QString imgFbDir = root.filePath(QStringLiteral("img_policy_fallback_ok"));
            QDir{}.mkpath(imgFbDir);
            const QString extOutDir = root.filePath(QStringLiteral("img_policy_fallback_ext"));
            QDir{}.mkpath(extOutDir);
            const QString primaryCallsLog = QDir(imgFbDir).filePath(QStringLiteral("primary_calls.txt"));
            const QString fallbackCallsLog = QDir(imgFbDir).filePath(QStringLiteral("fallback_calls.txt"));
            const QString stubScript = root.filePath(QStringLiteral("img_policy_fallback_stub.py"));
            writeFile(stubScript, QByteArray(R"PY(
import base64, json, os, sys
from pathlib import Path

role = sys.argv[1]
log_path = Path(sys.argv[2])
ext_dir = Path(sys.argv[3])
fail_limit = int(sys.argv[4])
prompt = sys.stdin.read()

if '"ok": true|false' in prompt or 'Reply with STRICT JSON only' in prompt:
    print(json.dumps({"ok": True, "reason": "looks great", "fix": ""}))
    sys.exit(0)

count = len(log_path.read_text().splitlines()) if log_path.exists() else 0
count += 1
with log_path.open("a", encoding="utf-8") as fh:
    fh.write(f"call {count}\n")

# Tiny valid 1x1 PNG (>64 bytes padded with tEXt chunk)
png_bytes = base64.b64decode(
    "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJggg=="
) + (b"\x00" * 128)

if role == "primary":
    if count <= fail_limit:
        print("Content safety policy blocked this image request.", file=sys.stderr)
        sys.exit(1)
    Path("image.png").write_bytes(png_bytes)
    print("image.png")
    sys.exit(0)
elif role == "fallback_ok":
    out_file = ext_dir / f"grok_generated_{count}.png"
    out_file.write_bytes(png_bytes)
    print(f"Generated image saved at {out_file}")
    sys.exit(0)
elif role == "fallback_quota":
    print("Grok weekly limit reached. Try again later.", file=sys.stderr)
    sys.exit(1)
)PY"));

            class StubImageCli final : public AbstractCli
            {
            public:
                QString name;
                QString script;
                QString role;
                QString logPath;
                QString extDir;
                int failLimit = 99;
                QString getName() const override { return name; }
                QString getDescription() const override { return QStringLiteral("Offline image policy fallback stub"); }
                bool canGenSvg() const override { return false; }
                bool canGenImages() const override { return true; }
                bool canGenVideosFromText() const override { return false; }
                bool canGenVideoFromImages() const override { return false; }
                QString getExecutable() const override { return QStandardPaths::findExecutable(QStringLiteral("python3")); }
                QStringList promptArgs() const override
                {
                    return {script, role, logPath, extDir, QString::number(failLimit)};
                }
                bool promptViaStdin() const override { return true; }
            };

            StubImageCli primaryRefuse;
            primaryRefuse.name = QStringLiteral("StubPrimaryImg");
            primaryRefuse.script = stubScript;
            primaryRefuse.role = QStringLiteral("primary");
            primaryRefuse.logPath = primaryCallsLog;
            primaryRefuse.extDir = extOutDir;
            primaryRefuse.failLimit = 99;

            StubImageCli fallbackOk;
            fallbackOk.name = QStringLiteral("StubGrokImg");
            fallbackOk.script = stubScript;
            fallbackOk.role = QStringLiteral("fallback_ok");
            fallbackOk.logPath = fallbackCallsLog;
            fallbackOk.extDir = extOutDir;

            QVariantMap imgSettings;
            imgSettings.insert(QStringLiteral("formatLabel"), QStringLiteral("vertical (9:16)"));
            imgSettings.insert(QStringLiteral("policyFallbackCli"), QVariant::fromValue<AbstractCli *>(&fallbackOk));
            imgSettings.insert(QStringLiteral("policyFallbackAfter"), 3);

            ImageGeneratorCli imgGen;
            AbstractImageGenerator::Result imgRes = awaitMedia(imgGen.generate(
                QStringLiteral("Editorial photo of woman in black pumps"),
                {}, 1, imgFbDir, imgSettings, &primaryRefuse));

            const int pCalls = QString::fromUtf8(readFile(primaryCallsLog)).trimmed().split(QLatin1Char('\n'), Qt::SkipEmptyParts).size();
            const int fCalls = QString::fromUtf8(readFile(fallbackCallsLog)).trimmed().split(QLatin1Char('\n'), Qt::SkipEmptyParts).size();
            require(imgRes.errorMessage.isEmpty() && imgRes.imagePaths.size() == 1
                        && QFileInfo::exists(QDir(imgFbDir).filePath(QStringLiteral("image.png")))
                        && pCalls == 3 && fCalls == 1,
                    "ImageGeneratorCli switches to policy fallback CLI after exactly 3 primary failures and recovers stdout image path");

            // Fallback quota graceful return: primary fails 3 times -> fallback hits quota -> primary recovers on try 4
            const QString imgFbQuotaDir = root.filePath(QStringLiteral("img_policy_fallback_quota"));
            QDir{}.mkpath(imgFbQuotaDir);
            const QString pqLog = QDir(imgFbQuotaDir).filePath(QStringLiteral("primary_q.txt"));
            const QString fqLog = QDir(imgFbQuotaDir).filePath(QStringLiteral("fallback_q.txt"));

            StubImageCli primaryRec;
            primaryRec.name = QStringLiteral("StubPrimaryRecImg");
            primaryRec.script = stubScript;
            primaryRec.role = QStringLiteral("primary");
            primaryRec.logPath = pqLog;
            primaryRec.extDir = extOutDir;
            primaryRec.failLimit = 3;

            StubImageCli fallbackQuota;
            fallbackQuota.name = QStringLiteral("StubGrokQuotaImg");
            fallbackQuota.script = stubScript;
            fallbackQuota.role = QStringLiteral("fallback_quota");
            fallbackQuota.logPath = fqLog;
            fallbackQuota.extDir = extOutDir;

            QVariantMap imgQSettings;
            imgQSettings.insert(QStringLiteral("formatLabel"), QStringLiteral("vertical (9:16)"));
            imgQSettings.insert(QStringLiteral("policyFallbackCli"), QVariant::fromValue<AbstractCli *>(&fallbackQuota));
            imgQSettings.insert(QStringLiteral("policyFallbackAfter"), 3);

            AbstractImageGenerator::Result imgQRes = awaitMedia(imgGen.generate(
                QStringLiteral("Editorial photo of woman in red boots"),
                {}, 1, imgFbQuotaDir, imgQSettings, &primaryRec));
            const int pqCalls = QString::fromUtf8(readFile(pqLog)).trimmed().split(QLatin1Char('\n'), Qt::SkipEmptyParts).size();
            const int fqCalls = QString::fromUtf8(readFile(fqLog)).trimmed().split(QLatin1Char('\n'), Qt::SkipEmptyParts).size();
            require(imgQRes.errorMessage.isEmpty() && imgQRes.imagePaths.size() == 1
                        && pqCalls == 4 && fqCalls == 1,
                    "When image policy fallback hits weekly quota, ImageGeneratorCli returns cleanly to primary CLI");
        }
    }

    // 3. End-to-end PaneGeneration::startAutoBatch regression test for outfit_upgrade_steps (QS-005N)
    {
        QFile::remove(logFile);
        QFile::remove(rejectOnceFlag);
        QTemporaryDir workTmp;
        const QDir work(workTmp.path());
        const QString prevWd = WorkingDirectoryManager::instance()->workingDir().absolutePath();
        WorkingDirectoryManager::instance()->setWorkingDir(work);

        // Write strategies.json with ONLY edu_3color_formula_video (outfit_upgrade_steps)
        const QJsonObject stratDoc{
            {QStringLiteral("schemaVersion"), 1},
            {QStringLiteral("cards"), QJsonArray{
                QJsonObject{
                    {QStringLiteral("id"), QStringLiteral("edu_3color_formula_video")},
                    {QStringLiteral("title"), QStringLiteral("Educational Video: 3-Color Winter Outfit Rule")},
                    {QStringLiteral("executionFormat"), QStringLiteral("outfit_upgrade_steps")},
                    {QStringLiteral("format"), QStringLiteral("video")},
                    {QStringLiteral("targetDurationSec"), 7},
                    {QStringLiteral("productCategory"), QStringLiteral("all")},
                    {QStringLiteral("comparisonAxis"), QStringLiteral("education_rule")},
                    {QStringLiteral("beliefTopicId"), QStringLiteral("edu_3color_winter_rule")},
                    {QStringLiteral("stepActions"), QJsonArray{
                        QStringLiteral("Rule Step 1: Monochrome black knit + charcoal trousers with plain flat shoes."),
                        QStringLiteral("Rule Step 2: Add a tailored charcoal wool coat and structured leather handbag."),
                        QStringLiteral("Rule Step 3: Swap flats for OUR EXACT CATALOG HEELS.")
                    }},
                    {QStringLiteral("visualDirection"), QStringLiteral("3-beat single-woman outfit upgrade")},
                    {QStringLiteral("hookTemplate"), QStringLiteral("The 3-color winter outfit rule")},
                    {QStringLiteral("overlayPolicy"), QStringLiteral("elegance_serif")},
                    {QStringLiteral("status"), QStringLiteral("proven_winner")}
                }
            }}
        };
        writeFile(work.filePath(QStringLiteral("strategies.json")),
                  QJsonDocument{stratDoc}.toJson(QJsonDocument::Indented));

        // Seed conflicting A/B properties ("2 models" + "slit midi dress") that previously leaked into QS-005N!
        TreeProperties props(work.filePath(QStringLiteral("props.json")));
        const QModelIndex modelProp = props.addProperty(QStringLiteral("Model"));
        props.addValue(modelProp, QStringLiteral("2 models, black & blond hair"),
                       QStringLiteral("2 models, one half asian half european black hair. One spanish blue eyes blond hair."));
        const QModelIndex outfitProp = props.addProperty(QStringLiteral("Outfit"));
        props.addValue(outfitProp, QStringLiteral("Slit midi dress"),
                       QStringLiteral("Matching elegant outfit including a slit midi dress"));
        TreeProperties arch(work.filePath(QStringLiteral("arch.json")));
        TableVideos vids(work.path());
        TableGenerationSettings gSettings(work.path());
        PreferredHashtags hashtags(work.path());
        PromptLessons lessons(work.path());
        FavoriteHooks hooks(work.path());
        FavoriteVideoPrompts favPrompts(work.path());
        SavedPrompts saved(work.path());

        const QString prodImg = work.filePath(QStringLiteral("heels_prod.png"));
        {
            QImage img(160, 288, QImage::Format_RGB32);
            img.fill(Qt::darkRed);
            require(img.save(prodImg), "save QS-005N regression product image");
        }

        // Seed enough history for reference_variant so it is NOT in cold-start calibration
        // (ensuring slot.useCardExecution == true for our outfit_upgrade_steps card!)
        const QJsonObject batchSpec{
            {QStringLiteral("accountId"), QStringLiteral("acc-qs005n")},
            {QStringLiteral("accountLabel"), QStringLiteral("TikTok · @pradize.test")},
            {QStringLiteral("profile"), QJsonObject{
                {QStringLiteral("brands"), QJsonArray{QStringLiteral("Pradize")}},
                {QStringLiteral("categories"), QJsonArray{QStringLiteral("SHOES")}}
            }},
            {QStringLiteral("products"), QJsonArray{
                QJsonObject{
                    {QStringLiteral("id"), QStringLiteral("prod-qs005n")},
                    {QStringLiteral("title"), QStringLiteral("Dark Burgundy 12cm Stiletto Heels")},
                    {QStringLiteral("color"), QStringLiteral("Dark burgundy")},
                    {QStringLiteral("brand"), QStringLiteral("Pradize")},
                    {QStringLiteral("categories"), QJsonArray{QStringLiteral("SHOES")}},
                    {QStringLiteral("localImage"), prodImg}
                }
            }},
            {QStringLiteral("approvedReferences"), QJsonArray{}},
            {QStringLiteral("generationsPerProduct"), 1},
            {QStringLiteral("includeImage"), false},
            {QStringLiteral("includeCarousel"), false},
            {QStringLiteral("includeVideo"), true},
            {QStringLiteral("videoGeneratorId"), softGen.getId()},
            {QStringLiteral("allowedVideoGenerators"), QJsonArray{softGen.getId()}},
            {QStringLiteral("suppressModalProgressDialog"), true}
        };

        // Pre-populate 10 published editorial_ab records so editorial_ab is not calibrating
        for (int i = 0; i < 10; ++i)
        {
            const QString genDir = work.filePath(QStringLiteral("projects/generations/seed_%1").arg(i));
            QDir{}.mkpath(genDir);
            writeFile(QDir(genDir).filePath(QStringLiteral("creative_dna.json")),
                      QJsonDocument{QJsonObject{
                          {QStringLiteral("strategy"), QStringLiteral("editorial_ab")},
                          {QStringLiteral("format"), QStringLiteral("video")}
                      }}.toJson(QJsonDocument::Compact));
        }

        PaneGeneration genPane(&props, &arch, &vids, &gSettings, &hashtags,
                               &lessons, &hooks, &favPrompts, &saved);
        genPane.setAvailableClis({&spyCli});

        require(genPane.startAutoBatch(batchSpec), "start QS-005N outfit_upgrade_steps auto-batch");
        QElapsedTimer timer;
        timer.start();
        while (genPane.isAutoBatchRunning() && timer.elapsed() < 45000)
        {
            QApplication::processEvents();
            QThread::msleep(20);
        }
        require(!genPane.isAutoBatchRunning(), "QS-005N regression auto-batch completed");
        require(vids.rowCount() == 1, "QS-005N regression auto-batch produced 1 video");

        const QStringList prompts = readLoggedPrompts();
        QString planPromptSeen;
        QString qaPromptSeen;
        for (const QString &p : prompts)
        {
            if (p.contains(QStringLiteral("auto_plan.json"))) planPromptSeen = p;
            if (p.contains(QStringLiteral("frames_check/"))) qaPromptSeen = p;
        }
        require(!planPromptSeen.isEmpty(), "captured batch planning prompt");
        require(planPromptSeen.contains(QStringLiteral("MANDATORY SINGLE-WOMAN CHAINED PROGRESSION RULE")),
                "outfit_upgrade_steps planning prompt enforces single-woman chained progression rule");
        require(!planPromptSeen.contains(QStringLiteral("2 models"))
                    && !planPromptSeen.contains(QStringLiteral("slit midi dress")),
                "outfit_upgrade_steps suppresses conflicting Model/Outfit A/B properties from planner prompt");
        require(!qaPromptSeen.isEmpty()
                    && qaPromptSeen.contains(QStringLiteral("'generation_source.png'"))
                    && qaPromptSeen.contains(QStringLiteral("CRITICAL CONTINUITY REQUIREMENT")),
                "outfit_upgrade_steps Video QA critic compares generation_source.png with strict pre-beat continuity");

        // Verify creative_dna.json has no polluted propertyValueIds from suppressed Model/Outfit properties
        const auto *rec0 = vids.recordAt(0);
        require(rec0 != nullptr, "QS-005N regression record exists");
        require(rec0->propertyValueIds.isEmpty(),
                "outfit_upgrade_steps VideoRecord does not record suppressed conflicting A/B propertyValueIds");
        QDirIterator dnaIt(work.filePath(QStringLiteral("projects/generations")),
                           {QStringLiteral("creative_dna.json")}, QDir::Files, QDirIterator::Subdirectories);
        bool checkedRealDna = false;
        while (dnaIt.hasNext())
        {
            const QString dnaPath = dnaIt.next();
            const QJsonObject dnaObj = QJsonDocument::fromJson(readFile(dnaPath)).object();
            if (dnaObj.value(QStringLiteral("shortCode")).toString() == rec0->shortCode)
            {
                checkedRealDna = true;
                require(dnaObj.value(QStringLiteral("propertyValueIds")).toArray().isEmpty(),
                        "outfit_upgrade_steps creative_dna.json does not record suppressed conflicting A/B propertyValueIds");
                const QDir recGenDir = QFileInfo(dnaPath).dir();
                require(!recGenDir.exists(QStringLiteral("final_video.mp4")),
                        "outfit_upgrade_steps delivers pure frame-0 live-motion video without static pre-beat still intros");
            }
        }
        require(checkedRealDna, "found and verified creative_dna.json for QS-005N regression video");

        if (!prevWd.isEmpty()) WorkingDirectoryManager::instance()->setWorkingDir(prevWd);
    }

    // 4. End-to-end PaneGeneration::startAutoBatch test for Quick Walking Clothing Upgrade (3 merged short clips)
    {
        QFile::remove(logFile);
        QFile::remove(rejectOnceFlag);
        QTemporaryDir walkTmp;
        const QDir work(walkTmp.path());
        const QString prevWd = WorkingDirectoryManager::instance()->workingDir().absolutePath();
        WorkingDirectoryManager::instance()->setWorkingDir(work);

        const QJsonObject stratDoc{
            {QStringLiteral("schemaVersion"), 2},
            {QStringLiteral("cards"), QJsonArray{
                QJsonObject{
                    {QStringLiteral("id"), QStringLiteral("walking_style_upgrade_quick_cuts")},
                    {QStringLiteral("name"), QStringLiteral("Quick Walking Clothing Upgrade: Style Switch")},
                    {QStringLiteral("archetype"), QStringLiteral("walking_outfit_upgrade")},
                    {QStringLiteral("executionFormat"), QStringLiteral("walking_outfit_upgrade")},
                    {QStringLiteral("preferredMediaKind"), QStringLiteral("video")},
                    {QStringLiteral("targetDurationSec"), 7},
                    {QStringLiteral("targetCategory"), QStringLiteral("all")},
                    {QStringLiteral("comparisonAxis"), QStringLiteral("outfit_pairing")},
                    {QStringLiteral("beliefTopicId"), QStringLiteral("walking_style_upgrade_cuts")},
                    {QStringLiteral("stepActions"), QJsonArray{
                        QStringLiteral("Beat 1: Casual denim jeans + simple knit walking in OUR EXACT CATALOG HEELS."),
                        QStringLiteral("Beat 2: Tailored wool coat + trousers mid-stride upgrade in OUR EXACT CATALOG HEELS."),
                        QStringLiteral("Beat 3: Luxury fur-trimmed coat evening upgrade in OUR EXACT CATALOG HEELS.")
                    }},
                    {QStringLiteral("visualDirection"), QStringLiteral("3 short merged walking clips upgrading style mid-stride")},
                    {QStringLiteral("hookTemplate"), QStringLiteral("Same heels, 3 outfit upgrades while walking")},
                    {QStringLiteral("overlayPolicy"), QStringLiteral("classic_black_pill")},
                    {QStringLiteral("status"), QStringLiteral("proven_winner")}
                }
            }}
        };
        writeFile(work.filePath(QStringLiteral("strategies.json")),
                  QJsonDocument{stratDoc}.toJson(QJsonDocument::Indented));

        TreeProperties props(work.filePath(QStringLiteral("props.json")));
        const QModelIndex bgProp = props.addProperty(QStringLiteral("Background"));
        props.addValue(bgProp, QStringLiteral("Corporate office workplace"),
                       QStringLiteral("Corporate office workplace desk background"));
        props.addValue(bgProp, QStringLiteral("Luxury light colored hotel"),
                       QStringLiteral("Luxury light colored hotel background"));
        const QModelIndex modelProp = props.addProperty(QStringLiteral("Model"));
        props.addValue(modelProp, QStringLiteral("2 models"),
                       QStringLiteral("2 models walking side by side"));
        TreeProperties arch(work.filePath(QStringLiteral("arch.json")));
        TableVideos vids(work.path());
        TableGenerationSettings gSettings(work.path());
        PreferredHashtags hashtags(work.path());
        PromptLessons lessons(work.path());
        FavoriteHooks hooks(work.path());
        FavoriteVideoPrompts favPrompts(work.path());
        SavedPrompts saved(work.path());

        const QString prodImg = work.filePath(QStringLiteral("heels_walk.png"));
        {
            QImage img(160, 288, QImage::Format_RGB32);
            img.fill(Qt::darkMagenta);
            require(img.save(prodImg), "save walking_outfit_upgrade product image");
        }
        for (int i = 0; i < 10; ++i)
        {
            const QString genDir = work.filePath(QStringLiteral("projects/generations/seed_w_%1").arg(i));
            QDir{}.mkpath(genDir);
            writeFile(QDir(genDir).filePath(QStringLiteral("creative_dna.json")),
                      QJsonDocument{QJsonObject{
                          {QStringLiteral("strategy"), QStringLiteral("editorial_ab")},
                          {QStringLiteral("format"), QStringLiteral("video")}
                      }}.toJson(QJsonDocument::Compact));
        }

        const QJsonObject batchSpec{
            {QStringLiteral("accountId"), QStringLiteral("acc-walk")},
            {QStringLiteral("accountLabel"), QStringLiteral("TikTok · @pradize.test")},
            {QStringLiteral("profile"), QJsonObject{
                {QStringLiteral("brands"), QJsonArray{QStringLiteral("Pradize")}},
                {QStringLiteral("categories"), QJsonArray{QStringLiteral("SHOES")}}
            }},
            {QStringLiteral("products"), QJsonArray{
                QJsonObject{
                    {QStringLiteral("id"), QStringLiteral("prod-walk")},
                    {QStringLiteral("title"), QStringLiteral("Black Patent 12cm Stiletto Heels")},
                    {QStringLiteral("color"), QStringLiteral("Black")},
                    {QStringLiteral("brand"), QStringLiteral("Pradize")},
                    {QStringLiteral("categories"), QJsonArray{QStringLiteral("SHOES")}},
                    {QStringLiteral("localImage"), prodImg}
                }
            }},
            {QStringLiteral("approvedReferences"), QJsonArray{}},
            {QStringLiteral("generationsPerProduct"), 1},
            {QStringLiteral("includeImage"), false},
            {QStringLiteral("includeCarousel"), false},
            {QStringLiteral("includeVideo"), true},
            {QStringLiteral("videoGeneratorId"), softGen.getId()},
            {QStringLiteral("allowedVideoGenerators"), QJsonArray{softGen.getId()}},
            {QStringLiteral("suppressModalProgressDialog"), true}
        };

        PaneGeneration genPane(&props, &arch, &vids, &gSettings, &hashtags,
                               &lessons, &hooks, &favPrompts, &saved);
        genPane.setAvailableClis({&spyCli});
        require(genPane.startAutoBatch(batchSpec), "start walking_outfit_upgrade auto-batch");
        QElapsedTimer timer;
        timer.start();
        while (genPane.isAutoBatchRunning() && timer.elapsed() < 45000)
        {
            QApplication::processEvents();
            QThread::msleep(20);
        }
        require(!genPane.isAutoBatchRunning(), "walking_outfit_upgrade auto-batch completed");
        require(vids.rowCount() == 1, "walking_outfit_upgrade produced 1 merged video");

        const QStringList prompts = readLoggedPrompts();
        QString planPromptSeen;
        int walkImgPrompts = 0;
        for (const QString &p : prompts)
        {
            if (p.contains(QStringLiteral("auto_plan.json"))) planPromptSeen = p;
            if (p.contains(QStringLiteral("walk_beat_1.png")) || p.contains(QStringLiteral("walk_beat_2.png")))
            {
                ++walkImgPrompts;
            }
        }
        require(planPromptSeen.contains(QStringLiteral("QUICK WALKING CLOTHING UPGRADE RULE"))
                    && planPromptSeen.contains(QStringLiteral("PRODUCT-OCCASION & SILHOUETTE MATCH"))
                    && planPromptSeen.contains(QStringLiteral("Luxury light colored hotel"))
                    && !planPromptSeen.contains(QStringLiteral("Corporate office workplace"))
                    && !planPromptSeen.contains(QStringLiteral("2 models")),
                "walking_outfit_upgrade swaps/blocks incompatible office backgrounds and Model overrides while preserving compatible winning Background properties");
        require(walkImgPrompts >= 2, "walking_outfit_upgrade generates chained walking beat frames");

        const auto *rec0 = vids.recordAt(0);
        require(rec0 != nullptr, "walking_outfit_upgrade record exists");
        QDirIterator dnaIt(work.filePath(QStringLiteral("projects/generations")),
                           {QStringLiteral("creative_dna.json")}, QDir::Files, QDirIterator::Subdirectories);
        bool verifiedWalkDna = false;
        while (dnaIt.hasNext())
        {
            const QString dnaPath = dnaIt.next();
            const QJsonObject dnaObj = QJsonDocument::fromJson(readFile(dnaPath)).object();
            if (dnaObj.value(QStringLiteral("shortCode")).toString() == rec0->shortCode)
            {
                const QDir recGenDir = QFileInfo(dnaPath).dir();
                verifiedWalkDna =
                    dnaObj.value(QStringLiteral("executionFormat")).toString() == QLatin1String("walking_outfit_upgrade")
                    && dnaObj.value(QStringLiteral("multiStepCount")).toInt() == 3
                    && recGenDir.exists(QStringLiteral("final_video.mp4"));
            }
        }
        require(verifiedWalkDna, "walking_outfit_upgrade merges 3 short live-motion clips into final_video.mp4 and records multiStepCount=3");

        if (!prevWd.isEmpty()) WorkingDirectoryManager::instance()->setWorkingDir(prevWd);
    }

    // 5. End-to-end PaneGeneration::startAutoBatch test for Multi-Product Same-Outfit Swap Carousel
    //    (deduplicating size-only variants, chaining Slide 2-4 from image_01.png) + Single Editorial
    //    Image auto-wrapped into a 5s Ken Burns TikTok MP4 (Path 1).
    {
        QFile::remove(logFile);
        QFile::remove(rejectOnceFlag);
        QTemporaryDir mpTmp;
        const QDir work(mpTmp.path());
        const QString prevWd = WorkingDirectoryManager::instance()->workingDir().absolutePath();
        WorkingDirectoryManager::instance()->setWorkingDir(work);

        const QJsonObject stratDoc{
            {QStringLiteral("schemaVersion"), 2},
            {QStringLiteral("cards"), QJsonArray{
                QJsonObject{
                    {QStringLiteral("id"), QStringLiteral("multi_product_same_outfit_swap")},
                    {QStringLiteral("name"), QStringLiteral("Carousel: Same Outfit, 4 Close Heels")},
                    {QStringLiteral("archetype"), QStringLiteral("multi_product_same_outfit_swap")},
                    {QStringLiteral("executionFormat"), QStringLiteral("multi_product_same_outfit_swap")},
                    {QStringLiteral("preferredMediaKind"), QStringLiteral("carousel")},
                    {QStringLiteral("targetDurationSec"), 0},
                    {QStringLiteral("targetCategory"), QStringLiteral("all")},
                    {QStringLiteral("comparisonAxis"), QStringLiteral("silhouette_choice")},
                    {QStringLiteral("beliefTopicId"), QStringLiteral("same_outfit_4_heels_swap")},
                    {QStringLiteral("visualDirection"), QStringLiteral("Same locked outfit swapping across 4 close catalog pumps")},
                    {QStringLiteral("hookTemplate"), QStringLiteral("Same outfit, 4 heels — which pair wins?")},
                    {QStringLiteral("overlayPolicy"), QStringLiteral("elegance_serif")},
                    {QStringLiteral("status"), QStringLiteral("proven_winner")}
                },
                QJsonObject{
                    {QStringLiteral("id"), QStringLiteral("single_image_women_quote_reel")},
                    {QStringLiteral("name"), QStringLiteral("5s Slow-Zoom Editorial Quote Poster")},
                    {QStringLiteral("archetype"), QStringLiteral("single_image_women_quote_reel")},
                    {QStringLiteral("executionFormat"), QStringLiteral("single_image_women_quote_reel")},
                    {QStringLiteral("preferredMediaKind"), QStringLiteral("image")},
                    {QStringLiteral("targetDurationSec"), 5},
                    {QStringLiteral("targetCategory"), QStringLiteral("all")},
                    {QStringLiteral("comparisonAxis"), QStringLiteral("women_quote")},
                    {QStringLiteral("beliefTopicId"), QStringLiteral("single_image_women_quote")},
                    {QStringLiteral("visualDirection"), QStringLiteral("Full-length editorial quote poster")},
                    {QStringLiteral("hookTemplate"), QStringLiteral("Wear the heels that make you walk taller.")},
                    {QStringLiteral("overlayPolicy"), QStringLiteral("elegance_serif")},
                    {QStringLiteral("status"), QStringLiteral("proven_winner")}
                }
            }}
        };
        writeFile(work.filePath(QStringLiteral("strategies.json")),
                  QJsonDocument{stratDoc}.toJson(QJsonDocument::Indented));

        TreeProperties props(work.filePath(QStringLiteral("props.json")));
        const QModelIndex bgProp = props.addProperty(QStringLiteral("Background"));
        props.addValue(bgProp, QStringLiteral("Luxury light colored hotel"),
                       QStringLiteral("Luxury light colored hotel background"));
        TreeProperties arch(work.filePath(QStringLiteral("arch.json")));
        TableVideos vids(work.path());
        TableGenerationSettings gSettings(work.path());
        PreferredHashtags hashtags(work.path());
        PromptLessons lessons(work.path());
        FavoriteHooks hooks(work.path());
        FavoriteVideoPrompts favPrompts(work.path());
        SavedPrompts saved(work.path());

        auto mkProdImg = [&](const QString &name, Qt::GlobalColor col) {
            const QString p = work.filePath(name);
            QImage img(180, 320, QImage::Format_RGB32);
            img.fill(col);
            require(img.save(p), "save multi-product test image");
            return p;
        };
        const QString img1 = mkProdImg(QStringLiteral("pump_adrienne.png"), Qt::black);
        const QString img1DupSize = mkProdImg(QStringLiteral("pump_adrienne_eu42.png"), Qt::darkGray);
        const QString img2 = mkProdImg(QStringLiteral("pump_solange.png"), Qt::darkRed);
        const QString img3 = mkProdImg(QStringLiteral("pump_vivienne.png"), Qt::darkBlue);
        const QString img4 = mkProdImg(QStringLiteral("pump_ines.png"), Qt::darkYellow);

        // Seed 10 prior generations so Cold-Start Calibration doesn't suppress Strategy Cards
        for (int i = 0; i < 10; ++i)
        {
            const QString genDir = work.filePath(QStringLiteral("projects/generations/seed_mp_%1").arg(i));
            QDir{}.mkpath(genDir);
            writeFile(QDir(genDir).filePath(QStringLiteral("creative_dna.json")),
                      QJsonDocument{QJsonObject{
                          {QStringLiteral("strategy"), QStringLiteral("editorial_ab")},
                          {QStringLiteral("format"), QStringLiteral("carousel")}
                      }}.toJson(QJsonDocument::Compact));
        }

        const QJsonObject batchSpec{
            {QStringLiteral("accountId"), QStringLiteral("acc-mp")},
            {QStringLiteral("accountLabel"), QStringLiteral("TikTok · @pradize.test")},
            {QStringLiteral("profile"), QJsonObject{
                {QStringLiteral("brands"), QJsonArray{QStringLiteral("Pradize")}},
                {QStringLiteral("categories"), QJsonArray{QStringLiteral("SHOES")}}
            }},
            {QStringLiteral("products"), QJsonArray{
                QJsonObject{
                    {QStringLiteral("id"), QStringLiteral("p-adrienne-40")},
                    {QStringLiteral("title"), QStringLiteral("Pradize Adrienne Pumps (Black, EU-40)")},
                    {QStringLiteral("color"), QStringLiteral("Black")},
                    {QStringLiteral("brand"), QStringLiteral("Pradize")},
                    {QStringLiteral("categories"), QJsonArray{QStringLiteral("SHOES")}},
                    {QStringLiteral("localImage"), img1}
                },
                QJsonObject{
                    {QStringLiteral("id"), QStringLiteral("p-adrienne-42")},
                    {QStringLiteral("title"), QStringLiteral("Pradize Adrienne Pumps (Black, EU-42)")},
                    {QStringLiteral("color"), QStringLiteral("Black")},
                    {QStringLiteral("brand"), QStringLiteral("Pradize")},
                    {QStringLiteral("categories"), QJsonArray{QStringLiteral("SHOES")}},
                    {QStringLiteral("localImage"), img1DupSize}
                },
                QJsonObject{
                    {QStringLiteral("id"), QStringLiteral("p-solange")},
                    {QStringLiteral("title"), QStringLiteral("Pradize Solange Pumps")},
                    {QStringLiteral("color"), QStringLiteral("Burgundy")},
                    {QStringLiteral("brand"), QStringLiteral("Pradize")},
                    {QStringLiteral("categories"), QJsonArray{QStringLiteral("SHOES")}},
                    {QStringLiteral("localImage"), img2}
                },
                QJsonObject{
                    {QStringLiteral("id"), QStringLiteral("p-vivienne")},
                    {QStringLiteral("title"), QStringLiteral("Pradize Vivienne Pumps")},
                    {QStringLiteral("color"), QStringLiteral("Navy")},
                    {QStringLiteral("brand"), QStringLiteral("Pradize")},
                    {QStringLiteral("categories"), QJsonArray{QStringLiteral("SHOES")}},
                    {QStringLiteral("localImage"), img3}
                },
                QJsonObject{
                    {QStringLiteral("id"), QStringLiteral("p-ines")},
                    {QStringLiteral("title"), QStringLiteral("Pradize Ines Pumps")},
                    {QStringLiteral("color"), QStringLiteral("Gold")},
                    {QStringLiteral("brand"), QStringLiteral("Pradize")},
                    {QStringLiteral("categories"), QJsonArray{QStringLiteral("SHOES")}},
                    {QStringLiteral("localImage"), img4}
                }
            }},
            {QStringLiteral("approvedReferences"), QJsonArray{}},
            {QStringLiteral("generationsPerProduct"), 1},
            {QStringLiteral("maxCreativesThisRun"), 2},
            {QStringLiteral("includeImage"), true},
            {QStringLiteral("includeCarousel"), true},
            {QStringLiteral("carouselHookOverlay"), true},
            {QStringLiteral("includeVideo"), false},
            {QStringLiteral("suppressModalProgressDialog"), true}
        };

        PaneGeneration genPane(&props, &arch, &vids, &gSettings, &hashtags,
                               &lessons, &hooks, &favPrompts, &saved);
        genPane.setAvailableClis({&spyCli});
        require(genPane.startAutoBatch(batchSpec), "start multi-product carousel + Ken Burns image auto-batch");
        QElapsedTimer timer;
        timer.start();
        while (genPane.isAutoBatchRunning() && timer.elapsed() < 45000)
        {
            QApplication::processEvents();
            QThread::msleep(20);
        }
        require(!genPane.isAutoBatchRunning(), "multi-product carousel + Ken Burns image auto-batch completed");
        require(vids.rowCount() == 2, "window cap 2 produced 1 Ken Burns single-image video + 1 multi-product carousel");

        const QStringList prompts = readLoggedPrompts();
        bool sawChainedSwapSlide2 = false;
        for (const QString &p : prompts)
        {
            if (p.contains(QStringLiteral("LOCKED ANCHOR CONTINUITY"))
                && p.contains(QStringLiteral("carousel_prod_2.png"))
                && p.contains(QStringLiteral("'image_01.png'")))
            {
                sawChainedSwapSlide2 = true;
            }
        }
        require(sawChainedSwapSlide2, "multi_product_same_outfit_swap chains Slide 2 from image_01.png with companion product photo");

        bool verifiedMultiProductCarousel = false;
        bool verifiedKenBurnsImage = false;
        QDirIterator dnaIt(work.filePath(QStringLiteral("projects/generations")),
                           {QStringLiteral("creative_dna.json")}, QDir::Files, QDirIterator::Subdirectories);
        while (dnaIt.hasNext())
        {
            const QString dnaPath = dnaIt.next();
            const QJsonObject dnaObj = QJsonDocument::fromJson(readFile(dnaPath)).object();
            const QDir recGenDir = QFileInfo(dnaPath).dir();
            if (dnaObj.value(QStringLiteral("executionFormat")).toString() == QLatin1String("multi_product_same_outfit_swap"))
            {
                const QJsonArray compArr = dnaObj.value(QStringLiteral("companionProductIds")).toArray();
                QStringList compIds;
                for (const QJsonValue &cv : compArr) compIds << cv.toString();
                verifiedMultiProductCarousel =
                    dnaObj.value(QStringLiteral("multiProductCount")).toInt() == 4
                    && !compIds.contains(QStringLiteral("p-adrienne-42"))
                    && recGenDir.exists(QStringLiteral("image_01.png"))
                    && recGenDir.exists(QStringLiteral("image_04.png"));
            }
            if (dnaObj.value(QStringLiteral("executionFormat")).toString() == QLatin1String("single_image_women_quote_reel"))
            {
                verifiedKenBurnsImage =
                    dnaObj.value(QStringLiteral("imageKenBurnsWrapped")).toBool(false)
                    && dnaObj.value(QStringLiteral("hasBakedImageText")).toBool(false)
                    && recGenDir.exists(QStringLiteral("image.png"))
                    && recGenDir.exists(QStringLiteral("final_video.mp4"))
                    && QFileInfo(recGenDir.filePath(QStringLiteral("final_video.mp4"))).size() > 1000;
            }
        }
        require(verifiedMultiProductCarousel,
                "multi_product_same_outfit_swap deduplicates size-only variants, picks 3 distinct companion products, and writes 4 slides");
        require(verifiedKenBurnsImage,
                "single_image_women_quote_reel wraps editorial image into a playable 5s Ken Burns final_video.mp4 and flags hasBakedImageText");

        if (!prevWd.isEmpty()) WorkingDirectoryManager::instance()->setWorkingDir(prevWd);
    }

    // 6. End-to-end PaneGeneration::startAutoBatch test for Proven Winner + 10 Dynamic Camera Views
    //    (multi_camera_views_10): identical opening frame + 10 camera views prompt + single-angle
    //    Camera view suppression + intentional multi-angle QA guidance + cameraViewCount=10 in DNA.
    {
        QFile::remove(logFile);
        QFile::remove(rejectOnceFlag);
        softGen.seenPrompts.clear();
        QTemporaryDir camTmp;
        const QDir work(camTmp.path());
        const QString prevWd = WorkingDirectoryManager::instance()->workingDir().absolutePath();
        WorkingDirectoryManager::instance()->setWorkingDir(work);

        const QJsonObject stratDoc{
            {QStringLiteral("schemaVersion"), 2},
            {QStringLiteral("cards"), QJsonArray{
                QJsonObject{
                    {QStringLiteral("id"), QStringLiteral("winner_10_camera_views_gemini")},
                    {QStringLiteral("name"), QStringLiteral("Proven Winner + 10 Dynamic Camera Views (Gemini)")},
                    {QStringLiteral("archetype"), QStringLiteral("multi_camera_views_10")},
                    {QStringLiteral("executionFormat"), QStringLiteral("multi_camera_views_10")},
                    {QStringLiteral("preferredMediaKind"), QStringLiteral("video")},
                    {QStringLiteral("targetDurationSec"), 8},
                    {QStringLiteral("targetCategory"), QStringLiteral("all")},
                    {QStringLiteral("comparisonAxis"), QStringLiteral("outfit_pairing")},
                    {QStringLiteral("beliefTopicId"), QStringLiteral("winner_10_camera_views")},
                    {QStringLiteral("visualDirection"), QStringLiteral("Same proven opening frame animated across 10 rapid camera views on Gemini")},
                    {QStringLiteral("hookTemplate"), QStringLiteral("Would you wear 12cm heels with this outfit?")},
                    {QStringLiteral("overlayPolicy"), QStringLiteral("classic_black_pill")},
                    {QStringLiteral("status"), QStringLiteral("proven_winner")}
                }
            }}
        };
        writeFile(work.filePath(QStringLiteral("strategies.json")),
                  QJsonDocument{stratDoc}.toJson(QJsonDocument::Indented));

        TreeProperties props(work.filePath(QStringLiteral("props.json")));
        const QModelIndex bgProp = props.addProperty(QStringLiteral("Background"));
        props.addValue(bgProp, QStringLiteral("Luxury light colored hotel"),
                       QStringLiteral("Luxury light colored hotel background"));
        const QModelIndex camProp = props.addProperty(QStringLiteral("Camera view"));
        props.addValue(camProp, QStringLiteral("One single camera front view"),
                       QStringLiteral("One single camera front view."));
        TreeProperties arch(work.filePath(QStringLiteral("arch.json")));
        TableVideos vids(work.path());
        TableGenerationSettings gSettings(work.path());
        PreferredHashtags hashtags(work.path());
        PromptLessons lessons(work.path());
        FavoriteHooks hooks(work.path());
        FavoriteVideoPrompts favPrompts(work.path());
        SavedPrompts saved(work.path());

        const QString prodImg = work.filePath(QStringLiteral("heels_10cam.png"));
        {
            QImage img(160, 288, QImage::Format_RGB32);
            img.fill(Qt::darkRed);
            require(img.save(prodImg), "save multi_camera_views_10 product image");
        }
        for (int i = 0; i < 10; ++i)
        {
            const QString genDir = work.filePath(QStringLiteral("projects/generations/seed_cam_%1").arg(i));
            QDir{}.mkpath(genDir);
            writeFile(QDir(genDir).filePath(QStringLiteral("creative_dna.json")),
                      QJsonDocument{QJsonObject{
                          {QStringLiteral("strategy"), QStringLiteral("editorial_ab")},
                          {QStringLiteral("format"), QStringLiteral("video")}
                      }}.toJson(QJsonDocument::Compact));
        }

        const QJsonObject batchSpec{
            {QStringLiteral("accountId"), QStringLiteral("acc-10cam")},
            {QStringLiteral("accountLabel"), QStringLiteral("TikTok · @pradize.test")},
            {QStringLiteral("profile"), QJsonObject{
                {QStringLiteral("brands"), QJsonArray{QStringLiteral("Pradize")}},
                {QStringLiteral("categories"), QJsonArray{QStringLiteral("SHOES")}}
            }},
            {QStringLiteral("products"), QJsonArray{
                QJsonObject{
                    {QStringLiteral("id"), QStringLiteral("prod-10cam")},
                    {QStringLiteral("title"), QStringLiteral("Pradize Solange 12cm Stiletto Pumps")},
                    {QStringLiteral("color"), QStringLiteral("Black")},
                    {QStringLiteral("brand"), QStringLiteral("Pradize")},
                    {QStringLiteral("categories"), QJsonArray{QStringLiteral("SHOES")}},
                    {QStringLiteral("localImage"), prodImg}
                }
            }},
            {QStringLiteral("approvedReferences"), QJsonArray{}},
            {QStringLiteral("generationsPerProduct"), 1},
            {QStringLiteral("includeImage"), false},
            {QStringLiteral("includeCarousel"), false},
            {QStringLiteral("includeVideo"), true},
            {QStringLiteral("videoGeneratorId"), softGen.getId()},
            {QStringLiteral("allowedVideoGenerators"), QJsonArray{softGen.getId()}},
            {QStringLiteral("suppressModalProgressDialog"), true}
        };

        PaneGeneration genPane(&props, &arch, &vids, &gSettings, &hashtags,
                               &lessons, &hooks, &favPrompts, &saved);
        genPane.setAvailableClis({&spyCli});
        require(genPane.startAutoBatch(batchSpec), "start multi_camera_views_10 auto-batch");
        QElapsedTimer timer;
        timer.start();
        while (genPane.isAutoBatchRunning() && timer.elapsed() < 45000)
        {
            QApplication::processEvents();
            QThread::msleep(20);
        }
        require(!genPane.isAutoBatchRunning(), "multi_camera_views_10 auto-batch completed");
        require(vids.rowCount() == 1, "multi_camera_views_10 produced 1 video");
        require(!softGen.seenPrompts.isEmpty()
                    && softGen.seenPrompts.first().contains(QStringLiteral("10 distinct, rapid camera views")),
                "multi_camera_views_10 directs video generator through 10 distinct camera views");

        const QStringList prompts = readLoggedPrompts();
        QString planPromptSeen;
        bool sawMultiAngleQaGuidance = false;
        for (const QString &p : prompts)
        {
            if (p.contains(QStringLiteral("auto_plan.json"))) planPromptSeen = p;
            if (p.contains(QStringLiteral("MULTI-CAMERA-VIEW CUTS ARE INTENTIONAL"))) sawMultiAngleQaGuidance = true;
        }
        require(planPromptSeen.contains(QStringLiteral("PROVEN WINNER + 10 CAMERA VIEWS RULE"))
                    && planPromptSeen.contains(QStringLiteral("Luxury light colored hotel"))
                    && !planPromptSeen.contains(QStringLiteral("One single camera front view")),
                "multi_camera_views_10 keeps winning Background while suppressing single-camera-view property conflicts");
        require(sawMultiAngleQaGuidance,
                "VideoGenerationWorkflow QA critic explicitly permits intentional multi-camera-view cuts");

        bool verifiedCamDna = false;
        QDirIterator dnaIt(work.filePath(QStringLiteral("projects/generations")),
                           {QStringLiteral("creative_dna.json")}, QDir::Files, QDirIterator::Subdirectories);
        while (dnaIt.hasNext())
        {
            const QString dnaPath = dnaIt.next();
            const QJsonObject dnaObj = QJsonDocument::fromJson(readFile(dnaPath)).object();
            if (dnaObj.value(QStringLiteral("executionFormat")).toString() == QLatin1String("multi_camera_views_10"))
            {
                verifiedCamDna = dnaObj.value(QStringLiteral("cameraViewCount")).toInt() == 10;
            }
        }
        require(verifiedCamDna, "multi_camera_views_10 records cameraViewCount=10 in creative_dna.json");

        // Also verify VideoGeneratorRouter::pickNextPreferring prefers a named candidate when non-exhausted
        VideoGeneratorRouter prefRouter = VideoGeneratorRouter::alternating({softGen.getId(), strictGen.getId()});
        require(prefRouter.pickNextPreferring(strictGen.getId()) == strictGen.getId(),
                "VideoGeneratorRouter::pickNextPreferring prefers specified available generator");
        prefRouter.markQuotaExceeded(strictGen.getId());
        require(prefRouter.pickNextPreferring(strictGen.getId()) == softGen.getId(),
                "VideoGeneratorRouter::pickNextPreferring fails over cleanly when preferred generator is exhausted");

        if (!prevWd.isEmpty()) WorkingDirectoryManager::instance()->setWorkingDir(prevWd);
    }
}

class FakeStoryCli final : public AbstractCli
{
public:
    QString script;
    QString role = "writer";
    QString getName() const override { return role; }
    QString getDescription() const override { return QStringLiteral("Offline storytelling check CLI"); }
    bool canGenSvg() const override { return false; }
    bool canGenImages() const override { return true; }
    bool canGenVideosFromText() const override { return false; }
    bool canGenVideoFromImages() const override { return false; }
    QString getExecutable() const override { return QStandardPaths::findExecutable(QStringLiteral("python3")); }
    QStringList promptArgs() const override { return {script, role}; }
};

static void checkWardrobeReviewHandoff(const QDir &root)
{
    using namespace Storytelling;
    FakeStoryCli cli;
    cli.script = root.filePath("wardrobe_review.py");
    writeFile(cli.script, QByteArray(R"PY(
import json
from pathlib import Path
import sys

prompt = sys.stdin.read()
stage = Path.cwd().name
data = json.loads(Path('input.json').read_text())
recover = 'recover_stages' in Path.cwd().parts
if stage.startswith('writer_'):
    out = dict(title='The letter ' + stage, story=(
        'Julia had come to the station to say goodbye to her sister. She had kept the old letter '
        'in her pocket for six years. At the gate she found her sister waiting on the wrong side, '
        'with two cups of tea going cold in her hands. Julia put her own suitcase down.\n\n'
        'The attendant asked Julia who the other ticket was for. “My sister.” Julia held the ticket '
        'out until Anna understood. Anna handed her the tea, took the ticket and stepped through the gate. '
        'For the first time in six years they boarded together.'))
    out['scenes'] = [dict(turn='Turn '+str(i), seconds=30) for i in range(10)]
    if recover and stage.startswith('writer_1'):
        if stage.endswith('_reviewer'):
            assert sys.argv[1]=='jury' and data['missingSeconds']==150
        else:
            out['scenes'] = out['scenes'][:5]
elif stage.startswith('competition'):
    out = dict(winner=1, reason='The sisters reconcile.', reviews=['Clear ending.', 'Similar ending.'])
    if recover and stage=='competition': out = {}
elif stage.startswith('polish_'):
    out = data['original']
    if stage=='polish_reviewer':
        assert sys.argv[1]=='jury' and data['review']['fixes']==['Give Anna a choice.']
        out['story'] += '\nAnna chose the train.'
elif stage.startswith('reader_'):
    assert 'Pradize coat' in data['premise'] and 'Pradize coat' not in data['draft']['story']
    # Reproduce the overnight review when its instructions leave wardrobe in scope.
    defer_wardrobe = 'Exclude missing or incomplete wardrobe integration from fixes, approval and keepMoments' in prompt
    out = dict(approved=defer_wardrobe, experience='Julia and Anna reconcile at the gate.',
               fixes=[] if defer_wardrobe else ['Show the requested Pradize coat and first-wear upgrade.'],
               keepLines=['My sister.'], keepMoments={'M1': 'Julia holds out the extra ticket.'})
    if recover and 'Anna chose' not in data['draft']['story']:
        out.update(approved=False,fixes=['Give Anna a choice.'])
elif stage.startswith('wardrobe'):
    assert 'Pradize coat' in data['brief']
    out = dict(story=data['draft']['story'] + '\n\nJulia put on the Pradize coat.',
               title=data['draft']['title'], ending='The sisters board together.',
               productionBible=dict(cast=[dict(characterId='heroine', name='Julia')],
                                    locations=[dict(locationId='station')],
                                    outfitLooks=[dict(lookId='coat', productIds=['coat_id'])]))
    if recover:
        if stage=='wardrobe_reviewer':
            assert sys.argv[1]=='jury' and 'Anna chose' in data['draft']['story'] and data['validationErrors']
        else:
            out['productionBible'].pop('locations')
else:
    raise ValueError(f'Unexpected stage before the user approves the story: {stage}')
Path('result.json').write_text(json.dumps(out))
)PY"));
    const auto temp = root.filePath("wardrobe_review");
    StoryProductionState state;
    state.templateId = "dramabox_long_microdrama";
    state.userBrief = "Julia and Anna reconcile at the station. Add a Pradize coat with an upgrade on first wear.";
    FeaturedProduct product;
    product.productId = "coat_id";
    product.displayName = "Coat";
    product.brand = "Pradize";
    state.bible.featuredProducts = {product};
    state.upgradeOverlay.enabled = true;
    bool reviewed = false;
    const auto planned = awaitMedia(StoryPlanner::planAndScoreStory(state, &cli, temp, {}, {}, {}, &cli, {},
        [&](const QString &, const QString &story) {
            reviewed = story.contains("Julia put on the Pradize coat.");
            return false;
        }));
    require(reviewed, "Pre-wardrobe review must let the story reach wardrobe and human review");
    require(!planned && state.shots.isEmpty(), "Stop at human review before planning shots");
    const QDir runs(QDir(temp).filePath("story_development"));
    const auto folders = runs.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    require(folders.size() == 1, "One planning run was started");
    const QDir run(runs.filePath(folders.first()));
    require(run.exists("wardrobe/result.json") && run.exists("story.md")
            && !run.exists("polish_2") && !run.exists("screenplay_1"),
            "Wardrobe work reaches human review without an unnecessary rewrite or any shot planning");
    FakeStoryCli reviewer;
    reviewer.script = cli.script;
    reviewer.role = "jury";
    const auto recovery = root.filePath("recover_stages");
    reviewed = false;
    const auto recovered = awaitMedia(StoryPlanner::planAndScoreStory(state, &cli, recovery, {}, {}, {}, &reviewer, {},
        [&](const QString &, const QString &story) {
            reviewed = story.contains("Anna chose the train.") && story.contains("Pradize coat");
            return false;
        }));
    require(!recovered && reviewed, "Reviewer must repair repeated writer, reader and wardrobe failures before user review");
    const QDir attempts(QDir(recovery).filePath("story_development"));
    const QDir cycle(attempts.filePath(attempts.entryList(QDir::Dirs | QDir::NoDotAndDotDot).first()));
    require(cycle.exists("writer_1_expand_2/result.json") && cycle.exists("writer_1_reviewer/result.json")
            && cycle.exists("competition_retry/result.json") && cycle.exists("polish_reviewer/result.json")
            && cycle.exists("reader_3/result.json") && cycle.exists("wardrobe_correction/result.json")
            && cycle.exists("wardrobe_reviewer/result.json") && !cycle.exists("screenplay_1"),
            "Retry the affected stage, hand off to reviewer and recheck while preserving the explicit user stop");
}

static void checkPradizeStorytellingAndProducts(const QDir &root)
{
    // 1. Product price auto-import from AmazonTemplate3 listing cache + persistent customization
    {
        const QDir amzRoot(root.filePath(QStringLiteral("mock_amz_prices")));
        amzRoot.mkpath(QStringLiteral("stores"));
        amzRoot.mkpath(QStringLiteral("sizing/B0SAVINA01-savina"));

        QImage prodImg(640, 800, QImage::Format_RGB32);
        prodImg.fill(QColor(35, 22, 42));
        require(prodImg.save(amzRoot.filePath(QStringLiteral("sizing/B0SAVINA01-savina/black-image-1.jpg"))),
                "save mock catalog product image");
        writeFile(amzRoot.filePath(QStringLiteral("sizing/B0SAVINA01-savina/settings.ini")),
                  "[aplus]\nuploadedAt=2026-01-01T00:00:00Z\n[sizing/skus]\nB0SAVINA01=SKU-SAVINA-38\n");

        const QJsonArray storeArr{
            QJsonObject{
                {QStringLiteral("asin"), QStringLiteral("B0SAVINA01")},
                {QStringLiteral("sku"), QStringLiteral("SKU-SAVINA-38")},
                {QStringLiteral("title"), QStringLiteral("Pradize Women High Heel Stiletto Pumps Black Patent")},
                {QStringLiteral("brand"), QStringLiteral("Pradize")},
                {QStringLiteral("color"), QStringLiteral("Black")},
                {QStringLiteral("categories"), QJsonArray{QStringLiteral("High Heels"), QStringLiteral("Pumps")}}
            }
        };
        writeFile(amzRoot.filePath(QStringLiteral("stores/A13V1IB3VIYZZH.json")),
                  QJsonDocument(storeArr).toJson(QJsonDocument::Indented));

        // Write hashed AmazonDataCache listing JSON: cache/amazon/v1/<acc>/<sha256("listing")>/<sha256(["A13V1IB3VIYZZH","SKU-SAVINA-38"])>.json
        const QString listingHash = QString::fromLatin1(
            QCryptographicHash::hash(QByteArrayLiteral("listing"), QCryptographicHash::Sha256).toHex());
        const QByteArray keyJson = QJsonDocument(QJsonArray{QStringLiteral("A13V1IB3VIYZZH"), QStringLiteral("SKU-SAVINA-38")})
            .toJson(QJsonDocument::Compact);
        const QString itemHash = QString::fromLatin1(
            QCryptographicHash::hash(keyJson, QCryptographicHash::Sha256).toHex());
        const QString cacheSubDir = QStringLiteral("cache/amazon/v1/acc_test/") + listingHash;
        amzRoot.mkpath(cacheSubDir);
        const QJsonObject listingCache{
            {QStringLiteral("fetchedUtc"), 1730000000},
            {QStringLiteral("payload"), QJsonObject{
                {QStringLiteral("body"), QJsonObject{
                    {QStringLiteral("offers"), QJsonArray{
                        QJsonObject{
                            {QStringLiteral("marketplaceId"), QStringLiteral("A13V1IB3VIYZZH")},
                            {QStringLiteral("offerType"), QStringLiteral("B2C")},
                            {QStringLiteral("price"), QJsonObject{
                                {QStringLiteral("currencyCode"), QStringLiteral("EUR")},
                                {QStringLiteral("amount"), QStringLiteral("49.99")}
                            }}
                        }
                    }}
                }}
            }}
        };
        writeFile(amzRoot.filePath(cacheSubDir + QLatin1Char('/') + itemHash + QStringLiteral(".json")),
                  QJsonDocument(listingCache).toJson(QJsonDocument::Compact));

        const ProductSource *src = ProductSource::all().value(QStringLiteral("amazon-template3"));
        require(src != nullptr, "amazon-template3 ProductSource registered");
        const ProductSource::Result importRes = src->read(amzRoot.absolutePath());
        require(importRes.error.isEmpty(), "ProductSource::read succeeds with listing cache");
        const QJsonArray imported = importRes.products;
        require(imported.size() == 1, "imported 1 product");
        const QJsonObject p0 = imported.first().toObject();
        require(qAbs(p0.value(QStringLiteral("price")).toDouble() - 49.99) < 0.01,
                "auto-imported Amazon listing cache price = 49.99");
        require(p0.value(QStringLiteral("currency")).toString() == QLatin1String("EUR"),
                "auto-imported Amazon listing cache currency = EUR");

        // Persist into ResearchStore, customize name/price, re-import, and verify customizations survive
        const QDir rsDir(root.filePath(QStringLiteral("mock_research_store")));
        rsDir.mkpath(QStringLiteral("."));
        ResearchStore store(rsDir.absolutePath());
        require(store.replaceProducts(imported, amzRoot.absolutePath()), "store initial products");
        const QString pid = p0.value(QStringLiteral("id")).toString();
        require(qAbs(ResearchStore::productEffectivePrice(store.product(pid)) - 49.99) < 0.01,
                "effective price defaults to imported Amazon price");
        require(store.updateProductCustomization(pid, QJsonObject{
            {QStringLiteral("customName"), QStringLiteral("Savina")},
            {QStringLiteral("customProductType"), QStringLiteral("Stiletto Pumps")},
            {QStringLiteral("customPrice"), 59.99},
            {QStringLiteral("customCurrency"), QStringLiteral("EUR")},
            {QStringLiteral("productUrl"), QStringLiteral("https://pradize.com/savina")},
            {QStringLiteral("upgradeClassification"), QStringLiteral("Epic")}
        }), "save product customization");

        // Re-import fresh products (without customizations) — ResearchStore must preserve overrides!
        require(store.replaceProducts(imported, amzRoot.absolutePath()), "re-import products");
        const QJsonObject surviving = store.product(pid);
        require(ResearchStore::productDisplayName(surviving) == QLatin1String("Savina"),
                "custom name survives AmazonTemplate3 re-import");
        require(ResearchStore::productEffectiveType(surviving) == QLatin1String("Stiletto Pumps"),
                "custom product type survives AmazonTemplate3 re-import");
        require(qAbs(ResearchStore::productEffectivePrice(surviving) - 59.99) < 0.01,
                "custom price override survives AmazonTemplate3 re-import");
        require(ResearchStore::productFormattedPrice(surviving).contains(QStringLiteral("59.99")),
                "formatted price reflects custom override");

        QJsonObject dna;
        ProductVideoIndex::applyProductFieldsToDna(dna, surviving);
        require(dna.value(QStringLiteral("productCustomName")).toString() == QLatin1String("Savina"),
                "DNA includes custom product name");
        require(qAbs(dna.value(QStringLiteral("productPrice")).toDouble() - 59.99) < 0.01,
                "DNA includes effective product price");
        require(!dna.contains(QStringLiteral("availableSizes")) && !dna.contains(QStringLiteral("shoeSizes")),
                "DNA intentionally omits shoe sizes");
    }

    // 2. UpgradeOverlayComposer: card rendering (all 3 styles), WAV SFX synth, and FFmpeg video+audio composition
    {
        const QDir ovDir(root.filePath(QStringLiteral("overlay_checks")));
        ovDir.mkpath(QStringLiteral("."));
        const QString thumbPath = ovDir.filePath(QStringLiteral("thumb.png"));
        QImage thumb(240, 320, QImage::Format_RGB32);
        thumb.fill(QColor(180, 40, 60));
        require(thumb.save(thumbPath), "save overlay product thumb");

        const QStringList styles{
            QStringLiteral("luxury_upgrade"),
            QStringLiteral("luxury_gaming"),
            QStringLiteral("gaming_rpg")
        };
        for (int i = 0; i < styles.size(); ++i)
        {
            UpgradeOverlayComposer::UpgradeOverlaySpec spec;
            spec.enabled = true;
            spec.visualStyle = styles[i];
            spec.productName = QStringLiteral("Savina");
            spec.productType = QStringLiteral("Stiletto Pumps");
            spec.showPrice = (i != 2);
            spec.priceText = QStringLiteral("59.99 €");
            spec.classification = QStringLiteral("Epic");
            spec.thumbnailPath = thumbPath;
            spec.stats = {{QStringLiteral("Elegance"), 35}, {QStringLiteral("Presence"), 40}};
            const QImage layer = UpgradeOverlayComposer::renderCardLayer(spec, 720, 1280);
            require(!layer.isNull() && layer.width() == 720 && layer.height() == 1280,
                    "rendered upgrade card layer matches 720x1280");
            int opaquePixels = 0;
            for (int y = 0; y < layer.height(); y += 4)
            {
                for (int x = 0; x < layer.width(); x += 4)
                {
                    if (qAlpha(layer.pixel(x, y)) > 120) ++opaquePixels;
                }
            }
            require(opaquePixels > 2000, "rendered upgrade card has visible non-transparent pixels");
        }

        const QString sfxWav = ovDir.filePath(QStringLiteral("unlock.wav"));
        QString sfxErr;
        require(UpgradeOverlayComposer::resolveOrSynthesizeSfx(QStringLiteral("pradize_unlock_01"), sfxWav, &sfxErr),
                "synthesize pradize_unlock_01 WAV SFX");
        const QByteArray wavBytes = readFile(sfxWav);
        require(wavBytes.startsWith("RIFF") && wavBytes.mid(8, 4) == "WAVE" && wavBytes.size() > 40000,
                "synthesized SFX is valid 48kHz stereo PCM WAV");

        const QString baseMp4 = ovDir.filePath(QStringLiteral("base_9x16.mp4"));
        mediaCommand("ffmpeg", {"-v", "error", "-y", "-f", "lavfi", "-i", "color=navy:s=720x1280:d=3:r=30",
            "-c:v", "libx264", "-pix_fmt", "yuv420p", baseMp4});

        UpgradeOverlayComposer::ComposeRequest req;
        req.inputVideoPath = baseMp4;
        req.outputVideoPath = ovDir.filePath(QStringLiteral("composited.mp4"));
        UpgradeOverlayComposer::UpgradeOverlaySpec ov;
        ov.enabled = true;
        ov.visualStyle = QStringLiteral("luxury_gaming");
        ov.productName = QStringLiteral("Savina");
        ov.productType = QStringLiteral("Stiletto Pumps");
        ov.showPrice = true;
        ov.priceText = QStringLiteral("59.99 €");
        ov.classification = QStringLiteral("Epic");
        ov.thumbnailPath = thumbPath;
        ov.triggerTimeSec = 0.8;
        ov.durationSec = 1.6;
        ov.soundEffectId = QStringLiteral("pradize_unlock_01");
        req.upgradeOverlays << ov;
        UpgradeOverlayComposer::TextCue cue;
        cue.text = QStringLiteral("Style Upgraded");
        cue.startSec = 0.2;
        cue.endSec = 2.2;
        cue.placement = QStringLiteral("subtitle");
        req.textCues << cue;

        const auto compRes = awaitMedia(UpgradeOverlayComposer::compose(req));
        require(compRes.error.isEmpty() && QFileInfo::exists(compRes.outputPath),
                "UpgradeOverlayComposer::compose succeeds");
        require(compRes.appliedOverlay && compRes.appliedAudio,
                "UpgradeOverlayComposer applied both visual overlay and unlock SFX audio");
        require(qAbs(videoDuration(compRes.outputPath) - 3.0) < 0.25,
                "composited video preserves ~3.0s duration");
        const QByteArray probeOut = mediaCommand(
            "ffprobe", {"-v", "error", "-show_entries", "stream=codec_type", "-of", "json", compRes.outputPath});
        const QString probeStr = QString::fromUtf8(probeOut);
        require(probeStr.contains(QStringLiteral("\"video\"")) && probeStr.contains(QStringLiteral("\"audio\"")),
                "composited video contains both video and mixed SFX audio streams");
    }

    // 3. StoryPlanner + StoryProductionWorkflow: deterministic TRIM_END repair, ESCALATED pause,
    //    teaser-first (~30%) assembly, crash/manifest resume without regenerating approved shots, and DNA
    {
        const QDir storyDir(root.filePath(QStringLiteral("story_workflow_checks")));
        storyDir.mkpath(QStringLiteral("."));

        class FakeStoryGenerator final : public AbstractVideoGenerator
        {
        public:
            mutable int calls = 0;
            QString getId() const override { return QStringLiteral("fake-story-flow"); }
            QString getName() const override { return QStringLiteral("Fake Story Flow"); }
            QCoro::Task<Result> generate(const QString &prompt, const QStringList &images,
                                        const QString &outputDir, const QVariantMap &settings) const override
            {
                Q_UNUSED(prompt);
                Q_UNUSED(images);
                Q_UNUSED(settings);
                ++calls;
                QDir().mkpath(outputDir);
                const QString mp4 = QDir(outputDir).filePath(QStringLiteral("flow_clip_%1.mp4").arg(calls));
                mediaCommand("ffmpeg", {"-v", "error", "-y", "-f", "lavfi",
                    "-i", QStringLiteral("testsrc2=s=360x640:d=4:r=24"),
                    "-c:v", "libx264", "-pix_fmt", "yuv420p", mp4});
                co_await QCoro::sleepFor(std::chrono::milliseconds(10));
                Result res;
                res.videoPath = mp4;
                res.creditsUsed = 5;
                co_return res;
            }
        };

        FakeStoryGenerator fakeStoryGen;
        AbstractVideoGenerator::Recorder recStory(&fakeStoryGen);
        const QString cliScript = storyDir.filePath(QStringLiteral("fake_story_cli.py"));
        const QString counterFile = storyDir.filePath(QStringLiteral("s03_counter.txt"));
        writeFile(cliScript, QStringLiteral(
            "import json, os, re, sys\n"
            "prompt = sys.stdin.read()\n"
            "cwd = os.getcwd()\n"
            "m = re.search(r\"as exactly '([^']+\\.png)'\", prompt)\n"
            "if m:\n"
            "    out_png = os.path.join(cwd, m.group(1))\n"
            "    from PIL import Image\n"
            "    os.makedirs(os.path.dirname(out_png), exist_ok=True)\n"
            "    Image.new('RGB', (360, 640), (70, 50, 95)).save(out_png)\n"
            "    print('done')\n"
            "    sys.exit(0)\n"
            "if 'Inspect generated keyframe' in prompt:\n"
            "    print(json.dumps({'ok':True}))\n"
            "    sys.exit(0)\n"
            "if 'BLIND STORY JURY' in prompt or 'openingHook' in prompt:\n"
            "    jury = {'openingHook':9,'curiosityRetention':9,'emotionalTransformation':9,'originality':8,\n"
            "            'causality':9,'payoff':9,'productDesirability':9,'shareability':8,'productionFeasibility':9,\n"
            "            'partsToRevise':[],'criticalDefects':[],'feedback':'Strong visual contrast and feasible shots'}\n"
            "    m_json = re.search(r\"'([^']+\\.json)'\", prompt)\n"
            "    if m_json:\n"
            "        with open(os.path.join(cwd, m_json.group(1)), 'w') as f: json.dump(jury, f)\n"
            "    print(json.dumps(jury))\n"
            "    sys.exit(0)\n"
            "if 'productionBible' in prompt and 'shots' in prompt:\n"
            "    m_json = re.search(r\"'([^']+\\.json)'\", prompt)\n"
            "    plan = {\n"
            "        'title': 'Savina Rooftop Upgrade',\n"
            "        'hookText': 'One pair changed the whole room',\n"
            "        'postDescription': 'Meet Savina by Pradize #pradize #highheels',\n"
            "        'emotionalTerritory': 'distinction',\n"
            "        'primaryTransformation': 'ordinary_to_extraordinary',\n"
            "        'teaserStopAfterShotIndex': 1,\n"
            "        'productionBible': {\n"
            "            'characterDescription': 'Stylish woman in tailored charcoal blazer',\n"
            "            'locationDescription': 'Golden-hour Parisian rooftop lounge',\n"
            "            'beforeOutfitDescription': 'Plain flats and simple jeans',\n"
            "            'afterOutfitDescription': 'Tailored blazer and Savina stiletto pumps',\n"
            "            'lightingStyle': 'Warm golden hour',\n"
            "            'continuityRules': 'Keep same face and exact Savina pumps'\n"
            "        },\n"
            "        'shots': [\n"
            "            {'shotId':'S01','narrativeFunction':'hook','sceneSummary':'Hesitant entrance','generationMode':'frames_to_video','generationDurationSec':4,'targetEditDurationSec':4.0,'startFramePrompt':'Woman entering lounge','videoPrompt':'Generate a video: Woman walks in slowly'},\n"
            "            {'shotId':'S02','narrativeFunction':'upgrade_reveal','sceneSummary':'Savina heel reveal','generationMode':'frames_to_video','generationDurationSec':4,'targetEditDurationSec':3.5,'triggerUpgradeOverlay':True,'startFramePrompt':'Close-up Savina pumps','videoPrompt':'Generate a video: Smooth glide onto Savina pumps'},\n"
            "            {'shotId':'S03','narrativeFunction':'payoff','sceneSummary':'Confident rooftop stride','generationMode':'frames_to_video','generationDurationSec':4,'targetEditDurationSec':4.0,'startFramePrompt':'Confident stride on rooftop','videoPrompt':'Generate a video: Woman strides confidently'}\n"
            "        ]\n"
            "    }\n"
            "    if m_json:\n"
            "        with open(os.path.join(cwd, m_json.group(1)), 'w') as f: json.dump(plan, f)\n"
            "    print(json.dumps(plan))\n"
            "    sys.exit(0)\n"
            "if 'shot S01' in prompt or 'S01' in prompt and 'repairAction' in prompt:\n"
            "    rev = {'status':'REJECTED','productAccuracy':92,'characterConsistency':90,'motionQuality':85,'narrativeExecution':90,\n"
            "           'defects':[{'code':'END_DEFORMATION','severity':'MAJOR','startSec':2.6,'endSec':4.0,'description':'Tail warp','confidence':0.95}],\n"
            "           'repairAction':'TRIM_END','trimToSec':2.4,'repairInstruction':'Trim tail','summary':'Clean before 2.4s'}\n"
            "    m_json = re.search(r\"'([^']+\\.json)'\", prompt)\n"
            "    if m_json:\n"
            "        with open(os.path.join(cwd, m_json.group(1)), 'w') as f: json.dump(rev, f)\n"
            "    print(json.dumps(rev))\n"
            "    sys.exit(0)\n"
            "if 'S03' in prompt and 'repairAction' in prompt:\n"
            "    rev = {'status':'REJECTED','productAccuracy':40,'characterConsistency':40,'motionQuality':40,'narrativeExecution':40,\n"
            "           'defects':[{'code':'PRODUCT_GEOMETRY_DRIFT','severity':'CRITICAL','startSec':0.0,'endSec':4.0,'description':'Heel drifted','confidence':0.95}],\n"
            "           'repairAction':'RETRY_SAME','repairInstruction':'Retry cleanly','summary':'Geometry drift'}\n"
            "    m_json = re.search(r\"'([^']+\\.json)'\", prompt)\n"
            "    if m_json:\n"
            "        with open(os.path.join(cwd, m_json.group(1)), 'w') as f: json.dump(rev, f)\n"
            "    print(json.dumps(rev))\n"
            "    sys.exit(0)\n"
            "rev = {'status':'APPROVED','productAccuracy':92,'characterConsistency':91,'motionQuality':90,'narrativeExecution':92,'defects':[],'repairAction':'APPROVE','summary':'Approved'}\n"
            "m_json = re.search(r\"'([^']+\\.json)'\", prompt)\n"
            "if m_json:\n"
            "    with open(os.path.join(cwd, m_json.group(1)), 'w') as f: json.dump(rev, f)\n"
            "print(json.dumps(rev))\n").toUtf8());
        Q_UNUSED(counterFile);

        FakeStoryCli storyCli;
        storyCli.script = cliScript;

        {
            using namespace Storytelling;
            FakeStoryCli studio;
            studio.script = storyDir.filePath("studio.py");
            writeFile(studio.script, QByteArray(R"PY(
import json, os, sys
prompt = sys.stdin.read()
stage = os.path.basename(os.getcwd())
if 'STORYBOARD SEQUENCE REVIEW' in prompt:
    assert sys.argv[1]=='visual'
    print(json.dumps(dict(ok=False,fixes=[],summary='Early reaction')))
    sys.exit()
data = json.load(open('input.json'))
assert sys.argv[1]==('jury' if stage.startswith(('competition','reader_','editor_','jury_','shot_screenplay_repair_','draft_4_','shot_patch_4')) else 'writer')
if stage.startswith('writer_'):
    assert '300 seconds' in prompt and 'Google Flow' not in prompt and 'coat_id' not in prompt
    if '_expand_' in stage:
        assert data['missingSeconds']==150 and data['previousDraft']['title']=='writer_1'
    else:
        assert set(data)=={'premise','language'}
    n = 5 if stage=='writer_1' else 11
    out = dict(title=stage,story=stage+'\n'+('She opened a letter from home.\n'*16)+'My sister.',
               scenes=[dict(turn='Letter '+str(i),seconds=30) for i in range(n)])
elif stage=='competition':
    assert len(set(x['story'] for x in data['stories'])) == 3
    assert data['stories'][0]['title']=='writer_1_expand_2'
    assert all(sum(x['seconds'] for x in draft['scenes']) >= 300 for draft in data['stories'])
    out = dict(winner=2,reason='The letter',reviews=['one','two','three'])
elif stage.startswith('polish_'):
    assert data['original']['title']=='writer_2' and 'coat_id' not in prompt
    out = data['original']
elif stage.startswith('reader_'):
    assert data['draft']['title']=='writer_2' and 'coat_id' not in prompt
    assert 'Exclude missing or incomplete wardrobe integration from fixes, approval and keepMoments' in prompt
    quote = 'Misquoted.' if stage=='reader_1' else 'My sister.'
    # The reader cannot veto a story that the user approved.
    approved = not data.get('approvedByUser', False)
    out = dict(approved=approved,experience='A moving ending',fixes=[] if approved else ['Review again'],
               keepLines=[quote],keepMoments={'M1':'The signature'})
elif stage=='wardrobe':
    assert 'coat_id' in prompt and data['draft']['title']=='writer_2'
    out = dict(title='The letter',story=data['draft']['story']+'\nShe wore her coat.',ending='She walks away',productionBible=dict(
        cast=[dict(characterId='heroine',name='Ana')],locations=[dict(locationId='park')],
        outfitLooks=[dict(lookId='coat',productIds=['coat_id'])]))
elif stage.startswith('screenplay_') or (stage=='editor_rebuild' and data['brief'].startswith('Reviewer rescue')):
    assert data['sourceStory']['story'].endswith('her coat.') and data['eligibleUpgradeIds']==['coat_id']
    chapters = []
    questions = dict(main='Will she leave?')
    for p in '123':
        q, fact = 'q'+p, 'heroine.clue'+p
        questions[q] = 'Who wrote letter '+p+'?'
        a = dict(id=p+'A',event='She sees the signature',learns=[fact],opens=[q]+(['main'] if p=='1' else []))
        b = dict(id=p+'B',event='She names the sender',emotion='decision',requires=[fact],line='My sister.',speakerId='heroine',
                 answers=[q]+(['main'] if p=='3' else []))
        pending = 'next'+p if p!='3' else ''
        if pending:
            questions[pending] = 'Will she act on clue '+p+'?'
            b['opens'] = [pending]
        if p!='1':
            a['answers'] = ['next'+str(int(p)-1)]
        if p=='1':
            a['preserves']=['M1']
        chapters.append(dict(day='D1',firstWearBeat='1A' if p=='1' else '',upgradeProductId='coat_id' if p=='1' else '',hook=q,description=q,
                             cliffhanger=q,cliffhangerId=pending,beats=[a,b]))
        short = data['brief'].startswith('Expand screenplay') and stage=='screenplay_1'
        if data['brief'].startswith('Reviewer rescue'):
            short = stage!='editor_rebuild'
            if not short: assert 'Expand by at least' in str(data['fix'])
        extra = [dict(id=p+'C'+str(i),event='Find clue '+str(i),editSec=6) for i in range(5 if short else 16)]
        if p=='1' and data['brief'].startswith('Decision on first wear'):
            a['emotion']='decision'
            extra += [dict(id=p+'D'+str(i),event='Discover consequence '+str(i),editSec=5) for i in range(12)]
        chapters[-1]['beats'][1 if p=='3' else 2:] = extra + ([b] if p=='3' else [])
    if data['brief'].startswith('Expand screenplay') and stage=='screenplay_2':
        assert any('Expand by at least' in item for item in data['fix'])
    out = dict(ending='Alone',decision='Leave',questions=questions,mainQuestionId='main',chapters=chapters)
elif stage == 'editor_repair':
    assert data['requestedRepairs'] == ['Give the signature discovery a visible reaction in 2A.']
    if data['brief'].startswith('Invalid screenplay repair'):
        out = dict(repairs=[dict(id='2A', changes=dict(requires=['heroine.clue3']))])
    else:
        out = dict(repairs=[dict(id='2A', changes=dict(event='She gasps at her sister’s signature.'))])
elif stage == 'editor_verify_repair':
    old = data['previousScreenplay']['chapters'][1]['beats'][0]
    new = data['screenplay']['chapters'][1]['beats'][0]
    assert old['event'] != new['event'] and all(new[k] == old[k] for k in old if k != 'event')
    out = dict(approved=True,episodes=['one','two','three'],fixes=[])
elif stage.startswith('editor_'):
    needs_repair = data['brief'].startswith(('Final screenplay repair', 'Invalid screenplay repair'))
    out = dict(approved=not needs_repair, episodes=['one','two','three'],
               fixes=['Give the signature discovery a visible reaction in 2A.'] if needs_repair else [])
elif stage.startswith('shot_screenplay_repair_'):
    assert data['criticalDefects'] == ['Part 2, 2A: Make the signature discovery audible.']
    assert [s['beat'] for s in data['shotMap'] if len(s['beat'])==2] == ['1A','1B','2A','2B','3A','3B']
    edits = [dict(id='2A', changes=dict(line='I know that signature.',speakerId='heroine'))]
    if data['brief'].startswith('Repair missing dialogue'):
        if stage.endswith('_correction'):
            assert any('firstWearBeat must identify a silent action' in e for e in data['validationErrors'])
            assert any(e['id']=='1A' for e in data['rejectedRepairs'])
            edits[0]['before'] = dict(event='She tilts the letter.',line='Wait, look at that.',speakerId='heroine')
            edits[0]['after'] = dict(event='She points at a letter.',line='That crooked J.',speakerId='heroine')
        else:
            edits.append(dict(id='1A', changes=dict(line='A coat.',speakerId='heroine')))
    out = dict(repairs=edits)
elif stage.startswith('draft_'):
    p = str(data['requestedPart'])
    routes_to_screenplay = data['brief'].startswith(('Repair missing dialogue', 'Resume unfinished direction'))
    if data['brief'].startswith('Resume missing part'):
        pass
    elif data['brief'].startswith('Reviewer rescue'):
        if stage.startswith('draft_4'): assert p=='2' and 'no shots' in data['fix']
    elif stage.startswith('draft_2') and data['brief'].startswith('Expand screenplay'):
        assert 'Combined edit' in data['fix'] and 'minimum 300s' in data['fix']
    elif stage.startswith('draft_2') and not routes_to_screenplay:
        assert p=='1' and 'repair' in data['fix'] and len(data['currentShots'])==18
    if stage.startswith('draft_2') and data['brief'].startswith('Repair missing dialogue'):
        assert p=='2' and len(data['currentShots'])==18
    shots = []
    for beat in data['screenplay']['chapters'][int(p)-1]['beats']:
        card = beat['id']=='1A'
        shot = dict(direction=dict(beat=beat['id'],playsLine=bool(beat.get('line')),
                                   atStart=['heroine'],enter=[],
                                   emotions={'heroine':'calm → curious -> alert'},cause='signature'),
                    characterIds=['heroine'],locationId='park',outfitLookId='coat',sceneSummary=beat['event'],
                    triggerUpgradeOverlay=card,featuredProductId='coat_id' if card else '',
                    generationMode='frames_to_video',generationDurationSec=6,targetEditDurationSec=6,
                    startFramePrompt='portrait',videoPrompt='read'+('x'*1100))
        if stage.startswith('draft_1') and data['brief'].startswith('Expand screenplay'):
            shot['targetEditDurationSec'] = 4
        if beat.get('emotion') == 'decision':
            shot['direction'].update(emotion='decision',listener='heroine',timing='before',trigger='signature',
                                     change='She steels herself.',holdSec=0.1)
        if data['brief'].startswith('Repair missing dialogue') and beat['id']=='2A' and beat.get('line'):
            # Reproduce the failed live run: duplicate dialogue across a split beat,
            # with a different speaker, different words and stale subtitles.
            shot.update(speakerId='wrong_actor',spokenDialogue='Invented line.',subtitleText='Old subtitle.')
            shots.append(dict(shot, direction=dict(shot['direction'], playsLine=False)))
        shots.append(shot)
    out = dict(shots=shots)
    if data['brief'].startswith('Reviewer rescue') and p=='2' and not stage.startswith('draft_4'):
        out = {}
    if data['brief'].startswith('Resume missing part') and p=='2' and not os.path.exists('../../../restored'):
        out = {}
elif stage.startswith('shot_patch_'):
    assert data['criticalDefects'] == ['S02 needs a readable handoff.']
    assert data['shots'][1]['shotId']=='S02'
    out=dict(patches=[dict(shotId='S02',changes=dict(videoPrompt='She accepts the letter.',targetEditDurationSec=4.0))])
elif stage.startswith('jury_'):
    assert data['shots'][-1]['direction']['beat']=='3B' and 'input.json' in prompt and data['combinedEditSec'] >= 300
    routes_to_screenplay = data['brief'].startswith(('Repair missing dialogue', 'Resume unfinished direction'))
    if routes_to_screenplay:
        missing = not any(shot['spokenDialogue']=='I know that signature.' for shot in data['shots'])
        notes = ['Part 2, 2A: Make the signature discovery audible.'] if missing else []
        # Older drafts saved only criticalDefects.
        screenplay_notes = notes if data['brief'].startswith('Repair missing dialogue') else []
        out = dict(openingHook=9,curiosityRetention=9,emotionalTransformation=9,originality=9,
                   causality=4 if missing else 9,payoff=9,productDesirability=9,shareability=9,
                   productionFeasibility=9,feedback='Read the signature aloud.',criticalDefects=notes,
                   screenplayIssues=screenplay_notes,partsToRevise=[2] if missing else [])
    elif data['brief'].startswith('Repair handoff'):
        missing = data['shots'][1]['videoPrompt']!='She accepts the letter.'
        if not missing:
            assert data['previousDefects']==['S02 needs a readable handoff.']
            assert data['shots'][1]['generationDurationSec']==6 and data['shots'][1]['targetEditDurationSec']==4
        out = dict(openingHook=9,curiosityRetention=9,emotionalTransformation=9,originality=9,causality=8,
                   payoff=9,productDesirability=9,shareability=9,productionFeasibility=5 if missing else 9,
                   feedback='repair',criticalDefects=['S02 needs a readable handoff.'] if missing else [],
                   screenplayIssues=[],partsToRevise=[1] if missing else [])
    else:
        revise = stage=='jury_1' and not data['brief'].startswith(('Resume missing part','Decision on first wear'))
        out = dict(openingHook=9,curiosityRetention=9,emotionalTransformation=9,originality=9,causality=5 if revise else 9,
                   payoff=9,productDesirability=9,shareability=9,productionFeasibility=9,feedback='repair',
                   criticalDefects=[],partsToRevise=[1] if revise else [])
else:
    raise ValueError(stage)
json.dump(out,open('result.json','w'))
)PY"));
            StoryProductionState drama;
            drama.templateId = "dramabox_long_microdrama";
            drama.competingWriters = true;
            drama.generatorId = fakeStoryGen.getId();
            FeaturedProduct product;
            product.productId = "coat_id";
            product.brand = "Pradize";
            product.displayName = "Coat";
            drama.bible.featuredProducts = {product};
            drama.upgradeOverlay.enabled = true;
            FakeStoryCli jury, visual;
            jury.role = "jury";
            visual.role = "visual";
            jury.script = visual.script = studio.script;
            const auto temp = storyDir.filePath("studio");
            bool reviewed = false;
            const auto review = [&](const QString &title, const QString &story) {
                reviewed = title == "writer_2" && story.endsWith("her coat.");
                return reviewed;
            };
            require(awaitMedia(StoryPlanner::planAndScoreStory(drama, &studio, temp,
                        [](const QString &line) { qInfo().noquote() << line; }, {}, {}, &jury, {}, review)) && reviewed,
                    "Three-part drama repairs low causality and reviews the complete screenplay");
            auto copy = StoryProductionState::fromJson(drama.toJson());
            require(copy.shots.size() == 54 && copy.scriptScore.causality == 9
                    && Development::validatePart(copy, 1).isEmpty() && Development::validateArc(copy.storyArc).isEmpty(),
                    "Signed off drama survives reload with daily wardrobe and cast");
            require(copy.storyArc.value("minimumDurationSec").toInt() == 300
                    && Development::plannedSeconds(copy) == 324 && Development::runtimeIssue(copy).isEmpty()
                    && Development::productionDir(temp, copy).exists("writer_1_expand_2/result.json"),
                    "Expand only the short writer before comparison and approve 18 shots per part");
            auto boundary = copy;
            for (int i = 0; i < 12; ++i) boundary.shots[i].targetEditDurationSec = 4;
            require(Development::runtimeIssue(boundary).isEmpty(), "A five-minute combined edit qualifies");
            boundary.shots[0].targetEditDurationSec -= 0.1;
            require(!Development::runtimeIssue(boundary).isEmpty(), "Reject 299.9s even with longer source footage");
            auto delivered = copy;
            for (const auto seconds : {299.9, 300.0})
            {
                const auto film = storyDir.filePath(QStringLiteral("duration_%1.mp4").arg(seconds));
                mediaCommand("ffmpeg", {"-v", "error", "-y", "-f", "lavfi", "-i",
                    QStringLiteral("color=black:s=16x16:r=10:d=%1").arg(seconds),
                    "-c:v", "libx264", "-preset", "ultrafast", film});
                const auto measured = awaitMedia(VideoClipProcessing::durationSeconds(film));
                require(qAbs(measured - seconds) < 0.001, "Read the actual exported video duration");
                for (auto &shot : delivered.shots)
                {
                    shot.state = "APPROVED";
                    shot.videoPath = film;
                }
                delivered.assemblyRecords.insert("full", QJsonObject{{"path", film}, {"durationSec", measured},
                    {"stamp", QFileInfo(film).lastModified().toMSecsSinceEpoch()},
                    {"fingerprint", Development::fingerprint(delivered, 0)}});
                require(Development::saveIssues(delivered, 0, film).isEmpty() == (seconds >= 300.),
                        "A short full export stays a draft even when the approved plan exceeded five minutes");
                require(Development::deliveryIssues(delivered, 1).isEmpty(),
                        "A single part has no five-minute minimum");
            }
            require(copy.storyArc.value("prose").toString().endsWith("her coat.")
                    && QFileInfo::exists(Development::productionDir(temp, copy).filePath("story.md")),
                    "Selected story is available after reload and as a separate reading copy");
            const auto declinedDir = storyDir.filePath("declined");
            bool declined = false;
            require(!awaitMedia(StoryPlanner::planAndScoreStory(copy, &studio, declinedDir, {}, {}, {}, &jury, {},
                        [&](const QString &, const QString &) { declined = true; return false; }))
                    && declined && copy.storyId == drama.storyId && copy.shots.size() == 54,
                    "Stopping at full story review keeps the existing production intact");
            QDir runs(QDir(declinedDir).filePath("story_development"));
            const auto folders = runs.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
            require(folders.size() == 1 && runs.exists(folders.first() + "/story.md")
                    && !runs.exists(folders.first() + "/screenplay_1"),
                    "Stop before spending any calls on adaptation");
            const auto draft = StoryPlanner::savedDramaDraft(copy, declinedDir);
            require(draft.value("title").toString() == "writer_2", "Find the polished draft even without an approved plan");
            auto changed = copy;
            changed.userBrief = "Different premise";
            require(StoryPlanner::savedDramaDraft(changed, declinedDir).isEmpty(), "Never use a draft from a different brief");
            const auto resumedDir = storyDir.filePath("resumed");
            auto resumed = drama;
            require(awaitMedia(StoryPlanner::planAndScoreStory(resumed, &studio, resumedDir, {}, {}, {}, &jury,
                        {}, review, draft)), "Plan shots from a saved story with explicit approval");
            const auto resumedRun = Development::productionDir(resumedDir, resumed);
            require(resumedRun.exists("wardrobe/result.json") && resumedRun.exists("screenplay_1/result.json")
                    && !resumedRun.exists("writer_1") && !resumedRun.exists("competition") && !resumedRun.exists("polish_1")
                    && resumed.storyArc.value("prose").toString() == drama.storyArc.value("prose").toString(),
                    "Resume the saved story without commissioning a new draft or rewriting the prose");
            auto expanded = drama;
            expanded.userBrief = "Expand screenplay";
            const auto expandedDir = storyDir.filePath("expand_screenplay");
            require(awaitMedia(StoryPlanner::planAndScoreStory(expanded, &studio, expandedDir, {}, {}, {}, &jury,
                        {}, review, draft)), "Expand a short adaptation without restarting the writers");
            const auto expandedRun = Development::productionDir(expandedDir, expanded);
            require(expandedRun.exists("screenplay_2/result.json") && !expandedRun.exists("editor_1")
                    && expandedRun.exists("draft_2_part_3/result.json") && !expandedRun.exists("jury_1")
                    && Development::plannedSeconds(expanded) >= 300,
                    "Short screenplays and short edits are expanded automatically before their respective reviews");
            auto repaired = drama;
            auto rescue = drama;
            rescue.userBrief = "Reviewer rescue";
            const auto rescueDir = storyDir.filePath("reviewer_rescue");
            require(awaitMedia(StoryPlanner::planAndScoreStory(rescue, &studio, rescueDir, {}, {}, {}, &jury,
                        {}, review, draft)), "Reviewer supplies a corrected screenplay and directs a repeatedly empty part");
            const auto rescuedRun = Development::productionDir(rescueDir, rescue);
            require(rescuedRun.exists("editor_rebuild/result.json") && rescuedRun.exists("editor_4/result.json")
                    && rescuedRun.exists("draft_4_part_2/result.json") && rescuedRun.exists("jury_4/result.json")
                    && !rescuedRun.exists("draft_2_part_1") && !rescuedRun.exists("draft_2_part_3"),
                    "Verify both corrected stages without restarting unaffected parts");
            auto conflict = drama;
            conflict.userBrief = "Decision on first wear";
            const auto conflictDir = storyDir.filePath("first_wear_decision");
            require(awaitMedia(StoryPlanner::planAndScoreStory(conflict, &studio, conflictDir, {}, {}, {}, &jury,
                        {}, review, draft)), "Separate the first wear and decision even when all 30 shot slots are occupied");
            const auto conflictRun = Development::productionDir(conflictDir, conflict);
            const auto &wear = conflict.shots.at(0);
            const auto &choice = conflict.shots.at(1);
            require(conflict.shotRangeForPart(1).second == 31 && conflictRun.exists("jury_1/result.json")
                    && !conflictRun.exists("draft_2_part_1") && wear.triggerUpgradeOverlay && !choice.triggerUpgradeOverlay
                    && wear.direction.value("beat") == "1A" && choice.direction.value("beat") == "1A"
                    && wear.direction.value("emotion") == "ordinary" && choice.direction.value("emotion") == "decision"
                    && choice.direction.value("holdSec").toDouble() >= 2 && choice.direction.value("trigger") == "signature"
                    && wear.spokenDialogue.isEmpty() && choice.spokenDialogue.isEmpty()
                    && Development::validatePart(StoryProductionState::fromJson(conflict.toJson()), 1).isEmpty(),
                    "One silent outfit shot followed by a measured decision, preserved through reload and jury review");
            conflict.shots.removeAt(1);
            require(!Development::validatePart(conflict, 1).isEmpty(), "The outfit cannot substitute for the decision");

            // Recreate an old interruption. Only the unaffected parts survived in the checkpoint.
            auto oldMaterial = QJsonDocument::fromJson(readFile(conflictRun.filePath("draft_1_part_1/input.json"))).object();
            for (const auto key : {"fix", "currentShots", "requestedPart"}) oldMaterial.remove(key);
            const auto priorPlan = QJsonDocument::fromJson(readFile(conflictRun.filePath("best.json"))).object();
            QJsonArray retained;
            for (const auto &v : priorPlan.value("shots").toArray())
                if (v.toObject().value("partNumber").toInt() != 1) retained.append(v);
            const auto legacyProject = storyDir.filePath("interrupted_first_wear");
            const QDir archived(QDir(legacyProject).filePath("story_development/old"));
            require(archived.mkpath("draft_1_part_1") && Development::writeObject(archived.filePath("pending_direction.json"),
                    {{"storyArc", priorPlan.value("storyArc")}, {"pendingParts", QJsonArray{1}}, {"shots", retained},
                     {"material", oldMaterial}}), "Save an interrupted first-wear plan");
            for (const auto &file : {QString("draft_1_part_1/input.json"), QString("draft_1_part_1/result.json")})
                require(QFile::copy(conflictRun.filePath(file), archived.filePath(file)), "Archive the merged shot");
            auto retryWear = drama;
            retryWear.shots.clear();
            retryWear.storyArc = {};
            retryWear.userBrief = conflict.userBrief;
            require(awaitMedia(StoryPlanner::planAndScoreStory(retryWear, &studio, legacyProject, {}, {}, {}, &jury,
                        {}, {}, {}, true)), "Recover a previously rejected combined first wear from the matching screenplay");
            const auto retryRun = Development::productionDir(legacyProject, retryWear);
            require(retryRun.exists("jury_1/result.json") && !retryRun.exists("draft_1_part_1")
                    && !retryRun.exists("writer_1") && retryWear.shots.size() == 67,
                    "Only the independent jury should run after the local repair");
            repaired.userBrief = "Final screenplay repair";
            const auto repairedDir = storyDir.filePath("repaired");
            require(awaitMedia(StoryPlanner::planAndScoreStory(repaired, &studio, repairedDir, {}, {}, {}, &jury,
                        {}, review, draft)), "Story editor can patch specific beats after three failed adaptations");
            const auto repairedRun = Development::productionDir(repairedDir, repaired);
            require(repairedRun.exists("editor_3/result.json") && repairedRun.exists("editor_verify_repair/result.json")
                    && !repairedRun.exists("screenplay_4") && repaired.shots[18].sceneSummary.contains("She gasps"),
                    "The verified repair reaches the director without a fourth screenplay rewrite");
            auto invalidRepair = drama;
            invalidRepair.userBrief = "Invalid screenplay repair";
            const auto invalidRepairDir = storyDir.filePath("invalid_repair");
            QStringList repairLog;
            require(!awaitMedia(StoryPlanner::planAndScoreStory(invalidRepair, &studio, invalidRepairDir,
                        [&](const QString &message) { repairLog << message; }, {}, {}, &jury, {}, review, draft))
                    && repairLog.join(" ").contains("reacts before learning heroine.clue3")
                    && invalidRepair.storyId == drama.storyId,
                    "Reject a last-pass repair that makes a character react before learning a fact");

            auto staging = drama;
            staging.userBrief = "Repair handoff";
            const auto stagingDir = storyDir.filePath("repair_staging");
            require(awaitMedia(StoryPlanner::planAndScoreStory(staging, &studio, stagingDir, {}, {}, {}, &jury,
                        {}, review, draft)), "Jury verifies a local staging fix without redrafting whole episodes");
            const auto stagingRun = Development::productionDir(stagingDir, staging);
            require(stagingRun.exists("shot_patch_2/result.json") && !stagingRun.exists("draft_2_part_1")
                    && staging.shots[1].videoPrompt == "She accepts the letter."
                    && staging.shots[1].spokenDialogue == "My sister." && staging.shots[0].triggerUpgradeOverlay,
                    "Local staging edits preserve other shots, spoken lines and unlocks");

            auto missedLine = drama;
            missedLine.userBrief = "Repair missing dialogue";
            const auto fixDir = storyDir.filePath("repair_missed_line");
            require(awaitMedia(StoryPlanner::planAndScoreStory(missedLine, &studio, fixDir, {}, {}, {}, &jury,
                        {}, review, draft)), "Shot jury routes missing dialogue back to the screenplay automatically");
            const auto fixRun = Development::productionDir(fixDir, missedLine);
            require(fixRun.exists("shot_screenplay_repair_1/screenplay.json")
                    && fixRun.exists("shot_screenplay_repair_1_correction/result.json")
                    && !fixRun.exists("draft_2_part_1") && !fixRun.exists("draft_2_part_3") && missedLine.shots.size() == 57,
                    "Correct the invalid first-wear repair and only redirect the affected part");
            require(missedLine.shots[0].triggerUpgradeOverlay && missedLine.shots[0].spokenDialogue.isEmpty()
                    && missedLine.shots[18].spokenDialogue == "Wait, look at that."
                    && missedLine.shots[18].subtitleText == missedLine.shots[18].spokenDialogue
                    && missedLine.shots[18].speakerId == "heroine"
                    && missedLine.shots[19].spokenDialogue.isEmpty() && missedLine.shots[19].subtitleText.isEmpty()
                    && missedLine.shots[20].speakerId == "heroine"
                    && missedLine.shots[20].spokenDialogue == "I know that signature."
                    && missedLine.shots[20].subtitleText == missedLine.shots[20].spokenDialogue
                    && missedLine.shots[21].spokenDialogue == "That crooked J."
                    && missedLine.shots[22].spokenDialogue == "My sister.",
                    "Bind the screenplay once on the selected shot and keep the first wear and inserts silent");

            StoryProductionState unfinished;
            unfinished.templateId = drama.templateId;
            unfinished.competingWriters = drama.competingWriters;
            unfinished.bible.featuredProducts = drama.bible.featuredProducts;
            unfinished.upgradeOverlay.enabled = true;
            unfinished.userBrief = "Resume unfinished direction";
            const auto unfinishedDir = storyDir.filePath("unfinished_direction");
            const auto stopped = awaitMedia(StoryPlanner::planAndScoreStory(unfinished, &studio, unfinishedDir,
                        [](const QString &message) { qInfo().noquote() << message; }, {}, {}, &jury));
            require(!stopped && unfinished.shots.isEmpty(), "An older rejected shot plan stays in the archive");
            QStringList continuationLog;
            const auto continued = awaitMedia(StoryPlanner::planAndScoreStory(unfinished, &studio, unfinishedDir,
                        [&](const QString &message) {
                            continuationLog << message;
                            qInfo().noquote() << message;
                        }, {}, {}, &jury, {}, {}, {}, true));
            require(continued, "Continue from the saved plan and jury notes without a human review");
            const auto continuationRun = Development::productionDir(unfinishedDir, unfinished);
            require(continuationLog.join(" ").contains("from its saved jury review")
                    && continuationRun.exists("shot_screenplay_repair_1/screenplay.json")
                    && continuationRun.exists("draft_1_part_2/result.json")
                    && !continuationRun.exists("draft_1_part_1") && !continuationRun.exists("draft_1_part_3")
                    && !continuationRun.exists("writer_1") && !continuationRun.exists("wardrobe")
                    && !continuationRun.exists("screenplay_1") && unfinished.shots[18].spokenDialogue == "I know that signature.",
                    "Continue directly from the affected shots and retain the rest of the approved story");

            auto interrupted = unfinished;
            interrupted.shots.clear();
            interrupted.storyArc = {};
            interrupted.userBrief = "Resume missing part";
            const auto retryDir = storyDir.filePath("missing_part");
            require(!awaitMedia(StoryPlanner::planAndScoreStory(interrupted, &studio, retryDir, {}, {}, {}, &jury,
                        {}, review, draft)), "Missing part must not be approved");
            writeFile(QDir(retryDir).filePath("restored"), QByteArray("ready"));
            require(awaitMedia(StoryPlanner::planAndScoreStory(interrupted, &studio, retryDir, {}, {}, {}, &jury,
                        {}, {}, {}, true)), "Resume after a missing part");
            const auto recovered = Development::productionDir(retryDir, interrupted);
            require(recovered.exists("draft_1_part_2") && recovered.exists("jury_1")
                    && !recovered.exists("writer_1") && !recovered.exists("screenplay_1")
                    && !recovered.exists("draft_1_part_1") && !recovered.exists("draft_1_part_3"),
                    "Structural interruptions also preserve the screenplay and working parts");

            copy.storyArc.insert("keepLines", QJsonArray{"Missing dialogue"});
            require(!Development::validateArc(copy.storyArc).isEmpty(), "Reject dropped signature dialogue");
            copy = drama;
            copy.storyArc.insert("keepMoments", QJsonObject{{"M1","The signature"},{"M2","A silent callback"}});
            require(!Development::validateArc(copy.storyArc).isEmpty(), "Reject dropped story action");
            copy = drama;
            copy.bible.featuredProducts[0].brand = "Zara";
            require(!Development::validatePart(copy, 1).isEmpty(), "No competing brand unlock");
            copy = drama;
            auto chapters = copy.storyArc.value("chapters").toArray();
            auto first = chapters.first().toObject();
            first.insert("firstWearBeat", "1B");
            chapters.replace(0, first);
            copy.storyArc.insert("chapters", chapters);
            require(!Development::validateArc(copy.storyArc).isEmpty() && !Development::validatePart(copy, 1).isEmpty(),
                    "Card must match the silent first wear");
            copy = drama;
            chapters = copy.storyArc.value("chapters").toArray();
            first = chapters.first().toObject();
            auto beats = first.value("beats").toArray();
            beats.prepend(beats.takeAt(1));
            first.insert("beats", beats);
            chapters.replace(0, first);
            copy.storyArc.insert("chapters", chapters);
            require(!Development::validateArc(copy.storyArc).isEmpty(), "Reject reaction before discovery");
            // Dialogue-only beats (empty event, non-empty line) must be accepted by validateArc;
            // only beats with BOTH event and line empty should be rejected.
            copy = drama;
            {
                auto ch2 = copy.storyArc.value("chapters").toArray();
                auto f2 = ch2.first().toObject();
                auto b2 = f2.value("beats").toArray();
                auto dialogueBeat = b2.at(1).toObject();
                dialogueBeat.insert("event", QString{});
                b2.replace(1, dialogueBeat);
                f2.insert("beats", b2);
                ch2.replace(0, f2);
                copy.storyArc.insert("chapters", ch2);
                require(Development::validateArc(copy.storyArc).isEmpty(),
                        "Accept dialogue-only beat when line is present and event is empty");
                dialogueBeat.insert("line", QString{});
                b2.replace(1, dialogueBeat);
                f2.insert("beats", b2);
                ch2.replace(0, f2);
                copy.storyArc.insert("chapters", ch2);
                require(!Development::validateArc(copy.storyArc).isEmpty(),
                        "Reject beat when both event and line are empty");
            }
            copy = drama;
            require(Direction::enabled(copy) && copy.shots[1].direction.value("holdSec").toDouble() == 2.,
                    "New drama protects decision time through the saved plan");
            copy.shots[1].direction.insert("emotion", "ordinary");
            require(!Development::validatePart(copy, 1).isEmpty(), "Director cannot drop the screenplay reaction");
            copy = drama;
            copy.shots[0].characterIds.append("unexpected");
            require(!Development::validatePart(copy, 1).isEmpty(), "Reject unplanned character at cut");
            copy = drama;
            copy.shots[1].spokenDialogue = "Different words";
            require(!Development::validatePart(copy, 1).isEmpty(), "Reject altered spoken reveal");
            copy = drama;
            copy.shots.removeAt(1);
            require(!Development::validatePart(copy, 1).isEmpty(), "Reject missing spoken reveal");
            copy = drama;
            copy.shots[0].targetEditDurationSec = 0.55;
            require(!Development::validatePart(copy, 1).isEmpty(), "Reject sub-second micro-cut shot");
            copy = drama;
            for (int extra = 0; extra < 16; ++extra)
            {
                auto dup = copy.shots[0];
                dup.shotId = QStringLiteral("SX%1").arg(extra);
                dup.triggerUpgradeOverlay = false;
                copy.shots.insert(1, dup);
            }
            require(!Development::validatePart(copy, 1).isEmpty(), "Reject more than 30 shots in a single part");
            ScriptScore invalid;
            require(!Development::readScore({}, invalid), "No approval from missing jury scores");
            const auto assets = QDir(temp).filePath("story_development/" + drama.storyArc.value("runId").toString() + "/story_assets");
            QDir().mkpath(assets);
            for (auto &shot : drama.shots)
            {
                shot.startFrameApproved = true;
                shot.startFramePath = QDir(assets).filePath(shot.shotId + ".png");
                QImage still(90, 160, QImage::Format_RGB32);
                still.fill(Qt::darkBlue);
                require(still.save(shot.startFramePath), "Stage storyboard image");
            }
            StoryProductionWorkflow board;
            board.setState(drama);
            TableGenerationSettings settings(storyDir.filePath("mock_settings.json"));
            QString reason;
            QObject::connect(&board, &StoryProductionWorkflow::paused, [&](const QString &r) { reason = r; });
            require(!awaitMedia(board.runProduction(temp, &settings, &visual, &studio, true))
                    && reason.contains("Early reaction") && fakeStoryGen.calls == 0,
                    "Rejected storyboard stops before spending video credits");
        }

        Storytelling::StoryProductionState st;
        st.storyId = QStringLiteral("check_story_1");
        st.templateId = QStringLiteral("gamer_outfit_upgrade");
        st.generatorId = fakeStoryGen.getId();
        st.teaserMode = true;
        st.teaserStopAfterShotIndex = 1; // S01 + S02 = teaser, S03 = remaining
        st.bible.productDisplayName = QStringLiteral("Savina");
        st.bible.productType = QStringLiteral("Stiletto Pumps");
        st.bible.productPriceText = QStringLiteral("59.99 €");
        st.upgradeOverlay.enabled = true;
        st.upgradeOverlay.visualStyle = QStringLiteral("luxury_gaming");
        st.upgradeOverlay.productName = QStringLiteral("Savina");
        st.upgradeOverlay.productType = QStringLiteral("Stiletto Pumps");
        st.upgradeOverlay.showPrice = true;
        st.upgradeOverlay.priceText = QStringLiteral("59.99 €");
        st.upgradeOverlay.soundEffectId = QStringLiteral("pradize_unlock_01");

        const bool planned = awaitMedia(Storytelling::StoryPlanner::planAndScoreStory(
            st, &storyCli, storyDir.absolutePath()));
        require(planned && st.shots.size() == 3, "StoryPlanner produced 3 shots");
        require(st.scriptScore.totalScore >= 80, "Blind Story Jury scored >= 80");
        st.shots[2].maxAttempts = 2;

        TableGenerationSettings genSettings(storyDir.filePath(QStringLiteral("gen_settings.json")));
        const QString manifestPath = storyDir.filePath(QStringLiteral("story_production.json"));

        Storytelling::StoryProductionWorkflow wf;
        wf.setManifestPath(manifestPath);
        wf.setState(st);

        require(awaitMedia(wf.generateAssets(storyDir.absolutePath(), &storyCli, &storyCli)),
                "Stage A generated Bible + shot keyframes");
        require(wf.state().shots[0].startFrameApproved && wf.state().shots[1].startFrameApproved,
                "shot start frames approved");

        // Stage B (teaser-only: stops after S02; S01 triggers deterministic TRIM_END to ~2.4s)
        require(awaitMedia(wf.runProduction(storyDir.absolutePath(), &genSettings, &storyCli, &storyCli, true)),
                "Stage B teaser production succeeds");
        require(wf.state().shots[0].state == QLatin1String("APPROVED"), "S01 approved via deterministic TRIM_END");
        require(!wf.state().shots[0].trimmedVideoPath.isEmpty()
                && qAbs(videoDuration(wf.state().shots[0].trimmedVideoPath) - 2.4) < 0.25,
                "S01 trimmed cleanly to ~2.4s");
        require(wf.state().shots[1].state == QLatin1String("APPROVED"), "S02 approved on first attempt");
        require(wf.state().shots[2].state != QLatin1String("APPROVED"), "S03 untouched in teaser mode");
        require(fakeStoryGen.calls == 2, "teaser mode generated exactly 2 clips");

        const QString teaserOut = storyDir.filePath(QStringLiteral("teaser_assembled.mp4"));
        const QString teaserRes = awaitMedia(wf.assembleVideo(storyDir.absolutePath(), teaserOut, true));
        require(!teaserRes.isEmpty() && QFileInfo::exists(teaserRes), "Stage C teaser assembly succeeded");

        // Reload manifest from disk into a fresh workflow instance & run full continuation
        Storytelling::StoryProductionState reloaded;
        require(Storytelling::StoryProductionState::loadFromFile(manifestPath, &reloaded),
                "reload persisted story_production.json");
        Storytelling::StoryProductionWorkflow wf2;
        wf2.setManifestPath(manifestPath);
        wf2.setState(reloaded);
        QString pausedReason;
        QObject::connect(&wf2, &Storytelling::StoryProductionWorkflow::paused,
                         [&pausedReason](const QString &r) { pausedReason = r; });

        const bool fullOk = awaitMedia(wf2.runProduction(storyDir.absolutePath(), &genSettings, &storyCli, &storyCli, false));
        require(!fullOk, "Stage B pauses when S03 exhausts retry budget");
        require(wf2.state().shots[2].state == QLatin1String("ESCALATED"), "S03 marked ESCALATED");
        require(!pausedReason.isEmpty(), "workflow emitted paused reason on escalation");
        require(fakeStoryGen.calls == 4, "resumed full run reused S01 & S02 without regenerating them (2 new S03 attempts)");

        // Manually trim & approve S03, then assemble full film
        require(awaitMedia(wf2.trimAndApproveShot(2, 2.5)), "manual trimAndApproveShot approves S03");
        const QString fullOut = storyDir.filePath(QStringLiteral("full_assembled.mp4"));
        const QString fullRes = awaitMedia(wf2.assembleVideo(storyDir.absolutePath(), fullOut, false));
        require(!fullRes.isEmpty() && QFileInfo::exists(fullRes), "Stage C full assembly succeeded");
        auto edited = wf2.state();
        require(Storytelling::Development::saveIssues(edited, 0, fullRes).isEmpty(), "Approved assembly can be saved");
        edited.shots[1].state = "ESCALATED";
        require(Storytelling::Development::saveIssues(edited, 0, fullRes).contains("S02"), "Block escalated shots");
        edited = wf2.state();
        edited.shots[1].subtitleText += "changed";
        require(!Storytelling::Development::saveIssues(edited, 0, fullRes).isEmpty(), "Block stale preview after edits");
        require(videoDuration(fullRes) > videoDuration(teaserRes), "full film is longer than teaser");

        const QJsonObject dna = wf2.state().toCreativeDna(QStringLiteral("STORY01"), QStringLiteral("acc_pradize"));
        require(dna.value(QStringLiteral("preserveOriginalAudio")).toBool() == true,
                "story creative DNA sets preserveOriginalAudio=true");
        require(dna.value(QStringLiteral("overlayPolicy")).toString() == QLatin1String("clean"),
                "story creative DNA sets overlayPolicy=clean");
        require(dna.value(QStringLiteral("storyTemplateId")).toString() == QLatin1String("gamer_outfit_upgrade"),
                "story creative DNA records templateId");
        require(dna.value(QStringLiteral("upgradeOverlayEnabled")).toBool() == true,
                "story creative DNA records upgradeOverlayEnabled");
        require(dna.value(QStringLiteral("totalCreditsUsed")).toInt() == 20,
                "story creative DNA records accumulated Google Flow creditsUsed");

        // A late visual reveal must be included even with a small sample budget.
        {
            const QString film = storyDir.filePath("long_cut.mp4");
            mediaCommand("ffmpeg", {"-v", "error", "-y", "-f", "lavfi", "-i", "color=red:s=64x96:r=5:d=60",
                "-vf", "drawbox=color=blue:t=fill:enable='gte(t,54)'", "-c:v", "libx264", film});
            FakeStoryCli viewer, jury;
            viewer.role = "visual";
            jury.role = "jury";
            jury.script = viewer.script = storyDir.filePath("viewer.py");
            writeFile(viewer.script, QByteArray(R"PY(
import json, sys, glob, os
from PIL import Image
prompt = sys.stdin.read()
if 'COLD AUDIENCE viewer' in prompt:
    assert sys.argv[1]=='visual'
    frames = sorted(glob.glob('frames/frame_*.jpg'))
    assert os.path.exists('film.mp4') and Image.open(frames[0]).getpixel((5,5))[0]>200
    assert Image.open(frames[-1]).getpixel((5,5))[2]>200
    print(json.dumps(dict(audioChecked=False,perceivedStory='late reveal',firstExit='12s')))
else:
    assert sys.argv[1]=='jury' and 'late reveal' in prompt
    print(json.dumps(dict(alignmentScore=90,productClarityScore=90,brandRecallScore=80,
                          emotionalImpactScore=90,passed=True,summary='clear')))
)PY"));
            Storytelling::StoryProductionState cut;
            cut.part2VideoPath = film;
            cut.enableSpokenDialogue = true;
            Storytelling::StoryProductionWorkflow screening;
            screening.setState(cut);
            const auto review = awaitMedia(screening.runColdAudienceReview(storyDir.absolutePath(), &viewer, 2, &jury));
            require(review.completed && review.passed && !review.suggestedEdits.isEmpty()
                    && screening.state().audienceReviews.contains("part2"),
                    "Review checks the final seconds of the selected part and flags unverified sound");
        }

        // 4. Human-in-the-Loop (HITL) continuity gate, upgrade-effect single-clip preview & last-frame extraction
        {
            const QDir hitlDir(root.filePath(QStringLiteral("story_hitl_checks")));
            hitlDir.mkpath(QStringLiteral("."));
            Storytelling::StoryProductionState hSt = st;
            hSt.storyId = QStringLiteral("check_hitl_1");
            hSt.humanInTheLoop = true;
            hSt.teaserMode = false;
            hSt.shots[0].state = QStringLiteral("ASSETS_APPROVED");
            hSt.shots[1].state = QStringLiteral("ASSETS_APPROVED");
            hSt.shots[2].state = QStringLiteral("ASSETS_APPROVED");
            hSt.shots[0].humanApproved = false;
            hSt.shots[1].humanApproved = false;
            hSt.shots[2].humanApproved = false;
            hSt.shots[0].videoPath.clear();
            hSt.shots[0].trimmedVideoPath.clear();
            hSt.shots[1].videoPath.clear();
            hSt.shots[1].trimmedVideoPath.clear();
            hSt.shots[2].videoPath.clear();
            hSt.shots[2].trimmedVideoPath.clear();

            Storytelling::StoryProductionWorkflow hWf;
            hWf.setManifestPath(hitlDir.filePath(QStringLiteral("story_production.json")));
            hWf.setState(hSt);
            int humanReadyShot = -1;
            QObject::connect(&hWf, &Storytelling::StoryProductionWorkflow::shotReadyForHumanReview,
                             [&humanReadyShot](int idx) { humanReadyShot = idx; });

            const int callsBeforeHitl = fakeStoryGen.calls;
            // With respectHumanGate=true, runProduction MUST pause right after Shot 0!
            const bool doneStep1 = awaitMedia(hWf.runProduction(
                hitlDir.absolutePath(), &genSettings, &storyCli, &storyCli, false, true));
            require(!doneStep1, "HITL mode pauses after Shot 0 for human confirmation");
            require(humanReadyShot == 0, "HITL emitted shotReadyForHumanReview(0)");
            require(fakeStoryGen.calls == callsBeforeHitl + 1, "HITL generated ONLY 1 clip before pausing");
            require(!hWf.state().shots[0].lastFrameImagePath.isEmpty()
                    && QFileInfo::exists(hWf.state().shots[0].lastFrameImagePath),
                    "HITL extracted Shot 0 ending frame for clip-to-clip continuity comparison");

            // Test one-click live upgrade-effect + SFX preview on Shot 0 before confirming
            const QString fxPreview = awaitMedia(hWf.previewShotWithUpgradeEffect(0, hitlDir.absolutePath()));
            require(!fxPreview.isEmpty() && QFileInfo::exists(fxPreview),
                    "HITL previewShotWithUpgradeEffect produced playable clip with card + SFX");

            // Confirm Shot 0 -> advance to Shot 1 (must pause again after Shot 1!)
            require(hWf.confirmShotByHuman(0, QStringLiteral("Style & golden lighting confirmed")),
                    "confirmShotByHuman marks Shot 0 humanApproved");
            require(hWf.state().shots[0].humanApproved, "Shot 0 humanApproved persisted");
            humanReadyShot = -1;
            const bool doneStep2 = awaitMedia(hWf.runProduction(
                hitlDir.absolutePath(), &genSettings, &storyCli, &storyCli, false, true));
            require(!doneStep2 && humanReadyShot == 1, "HITL advances to Shot 1 and pauses for human check");
            require(fakeStoryGen.calls == callsBeforeHitl + 2, "HITL skipped confirmed Shot 0 and generated only Shot 1");

            // 5. Surgical post-finish repair (patchFailedShot) regenerates ONLY Shot 1, leaving Shot 0 untouched
            const int callsBeforePatch = fakeStoryGen.calls;
            require(awaitMedia(hWf.patchFailedShot(
                        1, hitlDir.absolutePath(), &genSettings, &storyCli, &storyCli,
                        QStringLiteral("Match warm sunlight from S01 and keep royal blue heel sharp"), false)),
                    "patchFailedShot succeeds on targeted shot");
            require(fakeStoryGen.calls == callsBeforePatch + 1, "patchFailedShot regenerated ONLY 1 shot");
            require(hWf.state().shots[1].videoPrompt.contains(QStringLiteral("Match warm sunlight")),
                    "patchFailedShot embedded human fix instruction into shot prompt");

            // 6. True 2-Step Episodic Continuation (Part 1 -> Part 2 standalone upload + Full combined)
            hWf.state().humanInTheLoop = false;
            hWf.state().teaserStopAfterShotIndex = 0; // Shot 0 = Part 1, Shots 1..2 = Part 2
            hWf.state().shots[1].state = QStringLiteral("PLANNED");
            hWf.state().shots[1].startFramePath.clear();
            hWf.state().shots[1].videoPath.clear();
            hWf.state().shots[1].trimmedVideoPath.clear();
            hWf.state().shots[2].state = QStringLiteral("APPROVED");
            hWf.state().shots[2].videoPath = wf2.state().shots[1].videoPath; // valid clip

            const int callsBeforeP2 = fakeStoryGen.calls;
            require(awaitMedia(hWf.runPart2Production(
                        hitlDir.absolutePath(), &genSettings, &storyCli, &storyCli, false)),
                    "runPart2Production succeeds for Part 2 continuation");
            require(fakeStoryGen.calls == callsBeforeP2 + 1, "Part 2 generated ONLY missing Part 2 shot (never regenerated Part 1)");
            require(hWf.state().shots[1].startFramePath == hWf.state().shots[0].lastFrameImagePath,
                    "Part 2 opening shot auto-anchored to Part 1 ending frame for continuity");

            const QString p1Out = hitlDir.filePath(QStringLiteral("episodic_part1.mp4"));
            const QString p2Out = hitlDir.filePath(QStringLiteral("episodic_part2_standalone.mp4"));
            const QString p1Res = awaitMedia(hWf.assembleVideoScope(
                hitlDir.absolutePath(), p1Out, Storytelling::StoryProductionWorkflow::AssemblyScope::Part1Only));
            const QString p2Res = awaitMedia(hWf.assembleVideoScope(
                hitlDir.absolutePath(), p2Out, Storytelling::StoryProductionWorkflow::AssemblyScope::Part2Only));
            require(!p1Res.isEmpty() && QFileInfo::exists(p1Res), "Part 1 standalone video assembled");
            require(!p2Res.isEmpty() && QFileInfo::exists(p2Res), "Part 2 standalone video assembled for later upload");
            hWf.state().part1ShortCode = QStringLiteral("QS-PART1");
            const QJsonObject p1Dna = hWf.state().toCreativeDna(QStringLiteral("QS-PART1"), QStringLiteral("acc"), QStringLiteral("part1"));
            const QJsonObject p2Dna = hWf.state().toCreativeDna(QStringLiteral("QS-PART2"), QStringLiteral("acc"), QStringLiteral("part2"));
            require(p1Dna.value(QStringLiteral("storyPart")).toString() == QLatin1String("part1")
                    && p1Dna.value(QStringLiteral("hasPart2Pending")).toBool() == true,
                    "Part 1 DNA marks storyPart=part1 and hasPart2Pending=true");
            require(p2Dna.value(QStringLiteral("storyPart")).toString() == QLatin1String("part2")
                    && p2Dna.value(QStringLiteral("parentPart1ShortCode")).toString() == QLatin1String("QS-PART1"),
                    "Part 2 DNA marks storyPart=part2 and links parentPart1ShortCode");

            // 7. Batch Per-Clip Human Feedback (generate all clips unattended -> queue per-clip Keep/Trim/Fix -> apply together in ONE batch)
            const QDir batchFbDir(root.filePath(QStringLiteral("story_batch_feedback_checks")));
            batchFbDir.mkpath(QStringLiteral("."));
            Storytelling::StoryProductionState bSt = st;
            bSt.storyId = QStringLiteral("check_batch_fb_1");
            bSt.humanReviewMode = QStringLiteral("batch");
            bSt.humanInTheLoop = false;
            bSt.teaserMode = false;
            bSt.shots[2].shotId = QStringLiteral("S04"); // So offline QA fixture approves all 3 shots on first pass
            for (auto &s : bSt.shots)
            {
                s.state = QStringLiteral("ASSETS_APPROVED");
                s.humanApproved = false;
                s.humanNote.clear();
                s.humanFeedbackAction.clear();
                s.videoPath.clear();
                s.trimmedVideoPath.clear();
                s.lastFrameImagePath.clear();
                s.attemptsUsed = 0;
            }
            // Note: S01 triggers deterministic TRIM_END -> approved; S02 & S04 approve directly!
            const QString batchManifest = batchFbDir.filePath(QStringLiteral("story_production.json"));
            Storytelling::StoryProductionWorkflow bWf;
            bWf.setManifestPath(batchManifest);
            bWf.setState(bSt);
            int batchReadyCount = -1;
            int perClipPauses = 0;
            QObject::connect(&bWf, &Storytelling::StoryProductionWorkflow::batchReviewReady,
                             [&batchReadyCount](int n) { batchReadyCount = n; });
            QObject::connect(&bWf, &Storytelling::StoryProductionWorkflow::shotReadyForHumanReview,
                             [&perClipPauses](int) { ++perClipPauses; });

            const int callsBeforeBatch = fakeStoryGen.calls;
            require(awaitMedia(bWf.runProduction(
                        batchFbDir.absolutePath(), &genSettings, &storyCli, &storyCli, false, true)),
                    "Batch review mode generates ALL 3 clips unattended without pausing between clips");
            require(perClipPauses == 0 && batchReadyCount == 3,
                    "Batch mode emits batchReviewReady(3) and never pauses after individual clips");
            require(fakeStoryGen.calls == callsBeforeBatch + 3,
                    "Batch mode generated all 3 clips in one pass");

            // Queue per-clip feedback for ALL 3 clips in one review session:
            //   Shot 0 (S01): Keep / Approve (0 regen cost)
            //   Shot 1 (S02): Trim to 2.1s (deterministic FFmpeg, 0 regen cost)
            //   Shot 2 (S04): Regenerate with specific human feedback note
            require(bWf.setClipHumanFeedback(0, QStringLiteral("approve"), QStringLiteral("Great opening hook")),
                    "queue Keep on Shot 0");
            require(bWf.setClipHumanFeedback(1, QStringLiteral("trim"), QStringLiteral("Trim tail wobble"), 2.1, false, false),
                    "queue Trim on Shot 1");
            require(bWf.setClipHumanFeedback(2, QStringLiteral("regenerate"),
                                             QStringLiteral("Keep exact gold ankle buckle sharp"), 0.0, false, false),
                    "queue Fix/Regenerate on Shot 2");

            // Verify per-clip feedback queue survives save/reload of story_production.json
            Storytelling::StoryProductionState bReloaded;
            require(Storytelling::StoryProductionState::loadFromFile(batchManifest, &bReloaded),
                    "reload story_production.json with queued per-clip feedback");
            require(bReloaded.humanReviewMode == QLatin1String("batch")
                        && !bReloaded.humanInTheLoop
                        && bReloaded.shots[0].humanApproved
                        && bReloaded.shots[1].humanFeedbackAction == QLatin1String("trim")
                        && qAbs(bReloaded.shots[1].humanTrimToSec - 2.1) < 0.01
                        && bReloaded.shots[2].humanFeedbackAction == QLatin1String("regenerate")
                        && bReloaded.shots[2].humanNote.contains(QStringLiteral("gold ankle buckle")),
                    "queued per-clip feedback actions, trim durations & notes survive disk reload");

            // Apply ALL queued per-clip feedback in ONE batch call
            const int callsBeforeApply = fakeStoryGen.calls;
            const auto fbRes = awaitMedia(bWf.applyAllClipFeedback(
                batchFbDir.absolutePath(), &genSettings, &storyCli, &storyCli));
            require(fbRes.ok && fbRes.approvedCount == 1 && fbRes.trimmedCount == 1
                        && fbRes.regeneratedCount == 1 && fbRes.failedCount == 0,
                    "applyAllClipFeedback executed 1 keep + 1 trim + 1 regen cleanly in one batch");
            require(fakeStoryGen.calls == callsBeforeApply + 1,
                    "applyAllClipFeedback spent ONLY 1 video generation call (untouched & trimmed clips cost 0!)");
            require(qAbs(videoDuration(bWf.state().shots[1].effectiveClipPath()) - 2.1) < 0.25,
                    "Shot 1 trimmed deterministically to ~2.1s during batch apply");
            require(bWf.state().shots[2].videoPrompt.contains(QStringLiteral("gold ankle buckle")),
                    "Shot 2 regenerated with per-clip human feedback embedded");

            // Verify Re-chain next clip option during batch apply:
            // Queue Shot 1 as regenerate with rechainNextClip=true -> auto-updates Shot 2's startFramePath & regenerates Shot 2!
            const int callsBeforeRechain = fakeStoryGen.calls;
            require(bWf.setClipHumanFeedback(1, QStringLiteral("regenerate"),
                                             QStringLiteral("Warmer golden sunlight"), 0.0, false, /*rechainNext=*/true),
                    "queue Shot 1 fix with rechainNextClip=true");
            const auto rechainRes = awaitMedia(bWf.applyAllClipFeedback(
                batchFbDir.absolutePath(), &genSettings, &storyCli, &storyCli));
            require(rechainRes.ok && rechainRes.regeneratedCount == 2 && rechainRes.rechainedCount == 1,
                    "rechainNextClip automatically propagated Shot 1 new end frame and re-synced Shot 2");
            require(fakeStoryGen.calls == callsBeforeRechain + 2,
                    "rechain regenerated Shot 1 + chained Shot 2 only");
            require(bWf.state().shots[2].startFramePath == bWf.state().shots[1].lastFrameImagePath,
                    "Shot 2 startFramePath updated to Shot 1 newly extracted lastFrameImagePath");

            // Verify WidgetStoryStudio inline Batch Per-Clip Feedback UI
            WidgetStoryStudio batchStudio({}, &genSettings, nullptr);
            batchStudio.setProjectDir(batchFbDir.absolutePath());
            auto *comboReview = batchStudio.findChild<QComboBox *>(QStringLiteral("comboStoryReviewMode"));
            auto *comboProdReview = batchStudio.findChild<QComboBox *>(QStringLiteral("comboStoryProdReviewMode"));
            auto *btnKeep = batchStudio.findChild<QPushButton *>(QStringLiteral("buttonStoryClipKeep"));
            auto *spinTrim = batchStudio.findChild<QDoubleSpinBox *>(QStringLiteral("spinStoryClipTrimSec"));
            auto *btnQueueTrim = batchStudio.findChild<QPushButton *>(QStringLiteral("buttonStoryClipQueueTrim"));
            auto *editFb = batchStudio.findChild<QLineEdit *>(QStringLiteral("editStoryClipFeedback"));
            auto *btnQueueFix = batchStudio.findChild<QPushButton *>(QStringLiteral("buttonStoryClipQueueFix"));
            auto *btnApplyAll = batchStudio.findChild<QPushButton *>(QStringLiteral("buttonStoryApplyAllFeedback"));
            auto *tableProd = batchStudio.findChild<QTableWidget *>(QStringLiteral("tableStoryProduction"));
            require(comboReview && comboProdReview && btnKeep && spinTrim && btnQueueTrim && editFb && btnQueueFix && btnApplyAll && tableProd,
                    "WidgetStoryStudio exposes full Batch Per-Clip Human Feedback controls");
            require(comboReview->currentData().toString() == QLatin1String("batch")
                        && comboProdReview->currentData().toString() == QLatin1String("batch"),
                    "WidgetStoryStudio defaults to Batch Clip Review mode in Tab 1 and Tab 4");
            tableProd->selectRow(0);
            QApplication::processEvents();
            btnKeep->click(); // keeps S01 and auto-advances to S02!
            QApplication::processEvents();
            require(tableProd->currentRow() == 1, "Keep button auto-advances to next clip for fast batch review");
            spinTrim->setValue(2.3);
            btnQueueTrim->click();
            QApplication::processEvents();
            tableProd->selectRow(2);
            QApplication::processEvents();
            editFb->setText(QStringLiteral("Preserve metallic heel shine"));
            btnQueueFix->click();
            QApplication::processEvents();
            require(btnApplyAll->isEnabled()
                        && btnApplyAll->text().contains(QStringLiteral("1 trim"))
                        && btnApplyAll->text().contains(QStringLiteral("1 fix")),
                    "Apply All Clip Feedback button live-displays queued 1 trim + 1 fix counts");

            // Verify compact responsive minimum size so WidgetStoryStudio NEVER blows MainWindow off-screen
            batchStudio.resize(1180, 760);
            batchStudio.show();
            QApplication::processEvents();
            const QSize minHint = batchStudio.minimumSizeHint();
            require(minHint.width() <= 650 && minHint.height() <= 550,
                    "WidgetStoryStudio keeps compact minimumSizeHint so MainWindow fits fully on screen");
            auto *btnPlan = batchStudio.findChild<QPushButton *>(QStringLiteral("buttonStoryPlanAi"));
            require(btnPlan != nullptr, "buttonStoryPlanAi exists");
            const QPoint planBottomRight = btnPlan->mapTo(&batchStudio, QPoint(btnPlan->width(), btnPlan->height()));
            require(planBottomRight.x() <= batchStudio.width() + 2,
                    "Tab 1 Plan button fits inside 1180px width without horizontal clipping");

            // Check MainWindow full-app minimumSizeHint across ALL tabs so the whole window fits a standard screen!
            const QString prevWd = WorkingDirectoryManager::instance()->workingDir().absolutePath();
            WorkingDirectoryManager::instance()->setWorkingDir(batchFbDir);
            {
                MainWindow mw;
                mw.show();
                QApplication::processEvents();
                const QSize mwMin = mw.minimumSizeHint();
                auto *tabs = mw.findChild<QTabWidget *>(QStringLiteral("tabWidget"));
                if (tabs)
                {
                    for (int ti = 0; ti < tabs->count(); ++ti)
                    {
                        const QSize tabMin = tabs->widget(ti)->minimumSizeHint();
                        if (tabMin.width() > 1280 || tabMin.height() > 780)
                        {
                            std::cerr << "Oversized MainWindow tab '" << tabs->tabText(ti).toStdString()
                                      << "': minSizeHint=" << tabMin.width() << "x" << tabMin.height() << "\n";
                        }
                    }
                }
                if (mwMin.width() > 1220 || mwMin.height() > 780)
                {
                    std::cerr << "MainWindow minimumSizeHint too large: "
                              << mwMin.width() << "x" << mwMin.height() << "\n";
                }
                require(mwMin.width() <= 1220 && mwMin.height() <= 780,
                        "MainWindow minimumSizeHint fits inside standard desktop screens without clipping");
            }
            if (!prevWd.isEmpty()) WorkingDirectoryManager::instance()->setWorkingDir(prevWd);
        }
    }
}

static void checkWorkspaceBrandScopeAndPricingFilter(const QDir &root)
{
    const QDir base(root.filePath(QStringLiteral("workspace_brand_filter_check")));
    base.mkpath(QStringLiteral("source/stores"));
    base.mkpath(QStringLiteral("source/sizing/P-PUMP/aplus"));
    base.mkpath(QStringLiteral("source/sizing/P-BOOT/aplus"));
    base.mkpath(QStringLiteral("source/sizing/P-SWIM/aplus"));
    base.mkpath(QStringLiteral("source/sizing/M-PUMP/aplus"));
    base.mkpath(QStringLiteral("ws_explicit"));
    base.mkpath(QStringLiteral("ws_infer"));

    const QDir source(base.filePath(QStringLiteral("source")));
    QImage hiRes(400, 600, QImage::Format_RGB32);
    hiRes.fill(QColor(QStringLiteral("#3b1d2e")));

    auto seedFolder = [&](const QString &folder, const QString &asin, const QString &sku) {
        const QDir sub(source.filePath(QStringLiteral("sizing/") + folder));
        require(hiRes.save(sub.filePath(QStringLiteral("image-01.jpg"))), "save high-res A+ photo");
        writeFile(sub.filePath(QStringLiteral("settings.ini")),
                  QStringLiteral("[aplus]\nuploadedAt=2026-01-01\n\n[sizing]\nskus\\%1=%2\n")
                      .arg(asin, sku).toUtf8());
        writeFile(sub.filePath(QStringLiteral("aplus/index.json")),
                  R"({"elements":[{"id":"img1","type":"image","versions":[{"desktop":"img1.png"}]}]})");
    };
    seedFolder(QStringLiteral("P-PUMP"), QStringLiteral("B0PRADPMP1"), QStringLiteral("PRD-PUMP-38"));
    seedFolder(QStringLiteral("P-BOOT"), QStringLiteral("B0PRADBOT1"), QStringLiteral("PRD-BOOT-39"));
    seedFolder(QStringLiteral("P-SWIM"), QStringLiteral("B0PRADSWM1"), QStringLiteral("PRD-SWIM-M"));
    seedFolder(QStringLiteral("M-PUMP"), QStringLiteral("B0MUSUPMP1"), QStringLiteral("MUS-PUMP-38"));

    // FR marketplace (Europe): Pradize Pump (79.99 EUR), Pradize Swimwear (39.00 EUR), Musuly Pump (49.00 EUR)
    const QJsonArray frCatalog{
        QJsonObject{{QStringLiteral("asin"), QStringLiteral("B0PRADPMP1")},
                    {QStringLiteral("sku"), QStringLiteral("PRD-PUMP-38")},
                    {QStringLiteral("title"), QStringLiteral("Pradize Velvet Stiletto Pumps")},
                    {QStringLiteral("brand"), QStringLiteral("Pradize")},
                    {QStringLiteral("category"), QStringLiteral("SHOES")},
                    {QStringLiteral("color"), QStringLiteral("Black")},
                    {QStringLiteral("price"), 79.99},
                    {QStringLiteral("currency"), QStringLiteral("EUR")}},
        QJsonObject{{QStringLiteral("asin"), QStringLiteral("B0PRADSWM1")},
                    {QStringLiteral("sku"), QStringLiteral("PRD-SWIM-M")},
                    {QStringLiteral("title"), QStringLiteral("Pradize Resort Swimsuit")},
                    {QStringLiteral("brand"), QStringLiteral("Pradize")},
                    {QStringLiteral("category"), QStringLiteral("SWIMWEAR")},
                    {QStringLiteral("color"), QStringLiteral("Blue")},
                    {QStringLiteral("price"), 39.00},
                    {QStringLiteral("currency"), QStringLiteral("EUR")}},
        QJsonObject{{QStringLiteral("asin"), QStringLiteral("B0MUSUPMP1")},
                    {QStringLiteral("sku"), QStringLiteral("MUS-PUMP-38")},
                    {QStringLiteral("title"), QStringLiteral("Musuly Classic Pumps")},
                    {QStringLiteral("brand"), QStringLiteral("Musuly")},
                    {QStringLiteral("category"), QStringLiteral("SHOES")},
                    {QStringLiteral("color"), QStringLiteral("Red")},
                    {QStringLiteral("price"), 49.00},
                    {QStringLiteral("currency"), QStringLiteral("EUR")}}
    };
    writeFile(source.filePath(QStringLiteral("stores/A13V1IB3VIYZZH.json")), QJsonDocument(frCatalog).toJson());

    // US marketplace (Americas): Pradize Thigh Boots (129.00 USD)
    const QJsonArray usCatalog{
        QJsonObject{{QStringLiteral("asin"), QStringLiteral("B0PRADBOT1")},
                    {QStringLiteral("sku"), QStringLiteral("PRD-BOOT-39")},
                    {QStringLiteral("title"), QStringLiteral("Pradize Suede Thigh High Boots")},
                    {QStringLiteral("brand"), QStringLiteral("Pradize")},
                    {QStringLiteral("category"), QStringLiteral("BOOT")},
                    {QStringLiteral("color"), QStringLiteral("Black")},
                    {QStringLiteral("price"), 129.00},
                    {QStringLiteral("currency"), QStringLiteral("USD")}}
    };
    writeFile(source.filePath(QStringLiteral("stores/ATVPDKIKX0DER.json")), QJsonDocument(usCatalog).toJson());

    const auto *importer = ProductSource::all().value(QStringLiteral("amazon-template3"));
    require(importer != nullptr, "amazon-template3 ProductSource registered");

    // 1. Discover facets (brands & brand-filtered categories)
    const auto allFacets = importer->discoverFacets(source.path());
    require(allFacets.brands.contains(QStringLiteral("Pradize"))
                && allFacets.brands.contains(QStringLiteral("Musuly")),
            "discoverFacets discovers both brands");
    const auto pradizeFacets = importer->discoverFacets(source.path(), QStringLiteral("Pradize"));
    require(pradizeFacets.categories.contains(QStringLiteral("SHOES"))
                && pradizeFacets.categories.contains(QStringLiteral("BOOT"))
                && pradizeFacets.categories.contains(QStringLiteral("SWIMWEAR")),
            "discoverFacets discovers Pradize categories");

    // 2. Scoped import skips Musuly and Pradize SWIMWEAR right at import time
    ProductSource::ScopeFilter scope;
    scope.brand = QStringLiteral("Pradize");
    scope.allowedCategories = {QStringLiteral("SHOES"), QStringLiteral("BOOT")};
    const auto scopedImport = importer->read(source.path(), scope);
    require(scopedImport.error.isEmpty()
                && scopedImport.products.size() == 2
                && scopedImport.skippedByWorkspaceScope == 2,
            "Scoped ProductSource::read keeps only Pradize SHOES/BOOT and skips 2 out-of-scope records");

    // 3. Unscoped full import followed by ResearchStore single-brand + optional categories binding
    const auto fullImport = importer->read(source.path());
    require(fullImport.error.isEmpty() && fullImport.products.size() == 4,
            "Unscoped ProductSource::read imports all 4 products");

    const QString wsExplicitPath = base.filePath(QStringLiteral("ws_explicit"));
    {
        ResearchStore store(wsExplicitPath);
        require(store.replaceProducts(fullImport.products, source.path()), "store all 4 products");
        require(store.products().size() == 4, "unscoped workspace returns all 4 stored products");

        require(store.setWorkspaceScope(QStringLiteral("Pradize"), {QStringLiteral("SHOES"), QStringLiteral("BOOT")}),
                "setWorkspaceScope persists single brand + optional categories");
        require(store.workspaceBrand() == QStringLiteral("Pradize")
                    && store.workspaceCategories().size() == 2,
                "workspaceBrand and workspaceCategories updated in memory");
        require(store.products().size() == 2 && store.allStoredProducts().size() == 4,
                "products() enforces workspace scope while preserving raw catalog in allStoredProducts()");

        // Verify customization of a scoped product does not drop hidden stored products
        QString pumpId;
        for (const auto &v : store.products())
        {
            if (v.toObject().value(QStringLiteral("sku")).toString() == QLatin1String("PRD-PUMP-38"))
            {
                pumpId = v.toObject().value(QStringLiteral("id")).toString();
            }
        }
        require(!pumpId.isEmpty(), "found Pradize pump product ID");
        require(store.updateProductCustomization(pumpId, QJsonObject{{QStringLiteral("customName"), QStringLiteral("Savina Gold")}}),
                "customize scoped product name");
        require(store.allStoredProducts().size() == 4 && store.products().size() == 2,
                "customizing a scoped product preserves all stored products and filtered view");

        // Verify PaneSettings Workspace Scope UI reflects & saves single-brand + optional categories
        TableGenerationSettings genSettings(wsExplicitPath);
        PaneSettings paneSettings(&genSettings, nullptr, nullptr, &store);
        auto *brandCombo = paneSettings.findChild<QComboBox *>(QStringLiteral("comboWorkspaceBrand"));
        auto *catSel = paneSettings.findChild<ProductTypeSelector *>(QStringLiteral("selectorWorkspaceCategories"));
        auto *btnSave = paneSettings.findChild<QPushButton *>(QStringLiteral("buttonSaveWorkspaceScope"));
        require(brandCombo && catSel && btnSave, "PaneSettings exposes Workspace Brand & Categories controls");
        require(brandCombo->currentText() == QLatin1String("Pradize"), "PaneSettings shows active single brand");
        require(catSel->selectedValues().size() == 2, "PaneSettings shows active optional categories");

        // Clear optional categories to All via PaneSettings -> now 3 Pradize products (including Swimwear) show, still 0 Musuly!
        catSel->setSelectedValues({});
        btnSave->click();
        QApplication::processEvents();
        require(store.workspaceBrand() == QLatin1String("Pradize")
                    && store.workspaceCategories().isEmpty()
                    && store.products().size() == 3,
                "Clearing optional categories keeps single Brand lock (Pradize) while showing all Pradize categories");

        // Restore SHOES + BOOT for Pricing filter checks below
        catSel->setSelectedValues({QStringLiteral("BOOT"), QStringLiteral("SHOES")});
        btnSave->click();
        QApplication::processEvents();
        require(store.products().size() == 2, "Restored Pradize footwear categories filter to 2 products");
    }

    // 4. Reload ResearchStore from disk -> verify settings.ini + research.json persistence
    {
        ResearchStore reloaded(wsExplicitPath);
        require(reloaded.workspaceBrand() == QLatin1String("Pradize")
                    && reloaded.workspaceCategories().size() == 2
                    && reloaded.products().size() == 2,
                "Workspace brand + categories survive full ResearchStore reload from settings.ini");

        // 5. Verify dedicated PaneProducts has 2 tables separated by a horizontal QSplitter:
        //    - Table 1 (tableProductsAvailable): Amazon catalog filtered by ProductFilterWidget;
        //      once a product is selected, it is removed from Table 1 and moved to Table 2!
        //    - Table 2 (tableProductsSelected): Selected Amazon + manually added products (e.g. Coat)
        //    - Story Video Generation (WidgetStoryStudio) strictly shows ONLY Table 2's selected products!
        PaneProducts paneProducts(&reloaded);
        auto *filterWidget = paneProducts.findChild<ProductFilterWidget *>(QStringLiteral("paneProductsFilterWidget"));
        auto *tablesSplit = paneProducts.findChild<QSplitter *>(QStringLiteral("splitterProductsTables"));
        auto *availTable = paneProducts.findChild<QTableWidget *>(QStringLiteral("tableProductsAvailable"));
        auto *selTable = paneProducts.findChild<QTableWidget *>(QStringLiteral("tableProductsSelected"));
        auto *btnSelectAmz = paneProducts.findChild<QPushButton *>(QStringLiteral("buttonProductsSelectAmazon"));
        auto *btnRemoveSel = paneProducts.findChild<QPushButton *>(QStringLiteral("buttonProductsRemoveSelected"));
        require(filterWidget && tablesSplit && availTable && selTable && btnSelectAmz && btnRemoveSel,
                "PaneProducts exposes ProductFilterWidget, horizontal QSplitter, Available table, Selected table & Move buttons");
        require(tablesSplit->orientation() == Qt::Horizontal && tablesSplit->count() == 2,
                "PaneProducts separates the 2 tables with a horizontal QSplitter");
        auto *brandBadge = filterWidget->findChild<QLabel *>(QStringLiteral("labelWorkspaceBrand"));
        require(brandBadge && brandBadge->text().contains(QStringLiteral("Pradize")),
                "ProductFilterWidget displays locked workspace brand pill");
        require(filterWidget->findChild<QLineEdit *>(QStringLiteral("lineEditColor")) == nullptr,
                "ProductFilterWidget intentionally omits Color filter");
        require(availTable->rowCount() == 2 && selTable->rowCount() == 0,
                "Initially all 2 Amazon products are in Available table and 0 in Selected table");

        // Before selecting any products, Story Video Generation strictly shows 0 selected products!
        TableGenerationSettings genSettings(wsExplicitPath);
        {
            WidgetStoryStudio emptyStudio({}, &genSettings, &reloaded);
            auto *emptyList = emptyStudio.findChild<QListWidget *>(QStringLiteral("listStoryProducts"));
            require(emptyList && emptyList->count() == 1,
                    "Story Video Generation strictly shows 0 catalog products until products are selected in Products tab");
        }

        // Filter Table 1 (Available Amazon Products) by SKU
        filterWidget->skuLineEdit()->setText(QStringLiteral("BOOT"));
        QApplication::processEvents();
        require(availTable->rowCount() == 1 && availTable->item(0, 3)->text().contains(QStringLiteral("PRD-BOOT-39")),
                "SKU filter narrows Available Amazon table to matching SKU");
        filterWidget->resetCurrentFilter();
        QApplication::processEvents();
        require(availTable->rowCount() == 2, "Reset filter restores all available Amazon products");

        // Filter by Title (matches customName "Savina Gold"!)
        filterWidget->titleLineEdit()->setText(QStringLiteral("Savina"));
        QApplication::processEvents();
        require(availTable->rowCount() == 1 && availTable->item(0, 0)->text().contains(QStringLiteral("Savina Gold")),
                "Title filter matches customized product display name");
        filterWidget->resetCurrentFilter();
        QApplication::processEvents();

        // Filter by multi-select ProductTypeSelector
        filterWidget->productTypeSelector()->setSelectedValues({QStringLiteral("BOOT")});
        QApplication::processEvents();
        require(availTable->rowCount() == 1 && availTable->item(0, 0)->text().contains(QStringLiteral("Thigh High Boots")),
                "ProductTypeSelector filters Available table to BOOT only");
        filterWidget->productTypeSelector()->setSelectedValues({QStringLiteral("BOOT"), QStringLiteral("SHOES")});
        QApplication::processEvents();
        require(availTable->rowCount() == 2, "ProductTypeSelector multi-select matches union of BOOT and SHOES");
        filterWidget->resetCurrentFilter();
        QApplication::processEvents();

        // Filter by Region (Europe vs Americas)
        const int idxAmericas = filterWidget->regionComboBox()->findData(QStringLiteral("Americas"));
        const int idxEurope = filterWidget->regionComboBox()->findData(QStringLiteral("Europe"));
        require(idxAmericas > 0 && idxEurope > 0, "Region combobox exposes Americas and Europe");
        filterWidget->regionComboBox()->setCurrentIndex(idxAmericas);
        QApplication::processEvents();
        require(availTable->rowCount() == 1 && availTable->item(0, 0)->text().contains(QStringLiteral("Thigh High Boots")),
                "Region Americas matches US marketplace product");
        filterWidget->regionComboBox()->setCurrentIndex(idxEurope);
        QApplication::processEvents();
        require(availTable->rowCount() == 1 && availTable->item(0, 0)->text().contains(QStringLiteral("Savina Gold")),
                "Region Europe matches FR marketplace product");
        filterWidget->resetCurrentFilter();
        QApplication::processEvents();

        // Filter by Min/Max price
        filterWidget->minPriceSpinBox()->setValue(100.0);
        QApplication::processEvents();
        require(availTable->rowCount() == 1 && availTable->item(0, 2)->text().contains(QStringLiteral("129")),
                "Min price 100 EUR keeps only 129 product");
        filterWidget->minPriceSpinBox()->setValue(0.0);
        filterWidget->maxPriceSpinBox()->setValue(90.0);
        QApplication::processEvents();
        require(availTable->rowCount() == 1 && availTable->item(0, 0)->text().contains(QStringLiteral("Savina Gold")),
                "Max price 90 EUR keeps only 79.99 product");
        filterWidget->resetCurrentFilter();
        QApplication::processEvents();

        // Named preset creation, Default protection, and settings.ini reload
        require(!filterWidget->renamePreset(0, QStringLiteral("CannotRenameDefault"))
                    && !filterWidget->deletePreset(0),
                "Default preset at index 0 cannot be renamed or deleted");
        require(filterWidget->addPreset(QStringLiteral("Luxury Boots")), "Create named preset");
        filterWidget->minPriceSpinBox()->setValue(100.0);
        filterWidget->productTypeSelector()->setSelectedValues({QStringLiteral("BOOT")});
        QApplication::processEvents();
        require(filterWidget->presetCount() == 2 && filterWidget->currentPresetName() == QLatin1String("Luxury Boots"),
                "Named preset active");

        ProductFilterWidget reloadedFilter;
        reloadedFilter.configurePersistenceFile(reloaded.workspaceSettingsPath(), QStringLiteral("productsFilter"));
        reloadedFilter.loadCurrentPreset();
        require(reloadedFilter.presetCount() == 2
                    && reloadedFilter.currentPresetName() == QLatin1String("Luxury Boots")
                    && qAbs(reloadedFilter.currentFilter().minPrice - 100.0) < 0.01
                    && reloadedFilter.currentFilter().productTypes == QStringList{QStringLiteral("BOOT")},
                "Named Pricing-style filter preset persists in workspace settings.ini across reload");
        filterWidget->loadPreset(0);
        filterWidget->resetCurrentFilter();
        QApplication::processEvents();

        // 5b. Select Savina Gold in Table 1 and click "→ Select" -> removed from Table 1 & moved to Table 2!
        int savinaRow = -1;
        QString savinaId;
        for (int r = 0; r < availTable->rowCount(); ++r)
        {
            if (availTable->item(r, 0)->text().contains(QStringLiteral("Savina Gold")))
            {
                savinaRow = r;
                savinaId = availTable->item(r, 0)->data(Qt::UserRole).toString();
                break;
            }
        }
        require(savinaRow >= 0 && !savinaId.isEmpty(), "located Savina Gold in Available Amazon table");
        availTable->selectRow(savinaRow);
        QApplication::processEvents();
        btnSelectAmz->click();
        QApplication::processEvents();
        require(availTable->rowCount() == 1 && !availTable->item(0, 0)->text().contains(QStringLiteral("Savina Gold")),
                "Selecting Savina Gold removes it from Table 1 (Available Amazon Products)");
        require(selTable->rowCount() == 1 && selTable->item(0, 0)->text().contains(QStringLiteral("Savina Gold")),
                "Selecting Savina Gold moves it into Table 2 (Selected Products)");

        // Removing Savina Gold from Table 2 returns it back to Table 1, then re-select it cleanly
        selTable->selectRow(0);
        QApplication::processEvents();
        btnRemoveSel->click();
        QApplication::processEvents();
        require(availTable->rowCount() == 2 && selTable->rowCount() == 0,
                "Removing Amazon product from Table 2 returns it back to Table 1");
        require(reloaded.setProductCurated(savinaId, true), "re-select Savina Gold");
        QApplication::processEvents();
        require(availTable->rowCount() == 1 && selTable->rowCount() == 1,
                "Savina Gold back in Selected table and absent from Available table");

        // 5c. Add a manual product of a brand-new category ("Coat") with image + link + product name -> appears directly in Table 2!
        const QString coatImgPath = base.filePath(QStringLiteral("camel_coat_source.png"));
        QImage coatImg(400, 600, QImage::Format_RGB32);
        coatImg.fill(QColor(QStringLiteral("#c19a6b")));
        require(coatImg.save(coatImgPath), "save manual coat source image");

        const QString coatId = reloaded.addManualProduct(
            QStringLiteral("Camel Wool Trench Coat"),
            QStringLiteral("Coat"),
            coatImgPath,
            QStringLiteral("https://pradize.com/coats/camel-trench"),
            189.0,
            QStringLiteral("EUR"));
        require(!coatId.isEmpty(), "addManualProduct created manual Coat product");
        QApplication::processEvents();

        const QJsonObject coatObj = reloaded.product(coatId);
        require(coatObj.value(QStringLiteral("isManual")).toBool()
                    && coatObj.value(QStringLiteral("category")).toString() == QLatin1String("Coat")
                    && coatObj.value(QStringLiteral("productUrl")).toString() == QLatin1String("https://pradize.com/coats/camel-trench")
                    && QFileInfo::exists(coatObj.value(QStringLiteral("localImage")).toString())
                    && coatObj.value(QStringLiteral("localImage")).toString().contains(QStringLiteral("product_images")),
                "manual Coat product persisted with copied workspace image, category, price & link");
        require(ResearchStore::productRestriction(coatObj, QJsonObject{{QStringLiteral("brands"), QJsonArray{QStringLiteral("Pradize")}},
                                                                       {QStringLiteral("categories"), QJsonArray{QStringLiteral("SHOES")}}}).isEmpty(),
                "manual product of new category (Coat) bypasses legacy Amazon category restriction");

        // Table 1 stays at 1 (only unselected Amazon Boot); Table 2 has 2 (Manual Coat + Selected Amazon Savina Gold)
        require(availTable->rowCount() == 1 && selTable->rowCount() == 2,
                "Available table has 1 unselected Amazon product; Selected table has 2 (1 Manual Coat + 1 Amazon Savina Gold)");
        require(reloaded.selectedProducts().size() == 2,
                "selectedProducts returns strictly approved Amazon (1) + manual Coat (1)");

        // 5d. WidgetStoryStudio (Story Video Generation) strictly shows ONLY the 2 selected products!
        WidgetStoryStudio studio({}, &genSettings, &reloaded);
        require(studio.findChild<ProductFilterWidget *>() == nullptr,
                "ProductFilterWidget moved out of WidgetStoryStudio into PaneProducts");
        auto *storySearch = studio.findChild<QLineEdit *>(QStringLiteral("editStoryProductSearch"));
        auto *prodList = studio.findChild<QListWidget *>(QStringLiteral("listStoryProducts"));
        require(storySearch != nullptr && prodList != nullptr,
                "WidgetStoryStudio uses simple search bar over selected products list");
        require(prodList->count() == 3, "Custom photo row + 2 selected products (Savina Gold + Camel Wool Trench Coat)");
        bool sawCoat = false, sawSavina = false, sawUnapprovedBoot = false;
        for (int i = 1; i < prodList->count(); ++i)
        {
            const QString txt = prodList->item(i)->text();
            if (txt.contains(QStringLiteral("Camel Wool Trench Coat"))) sawCoat = true;
            if (txt.contains(QStringLiteral("Savina Gold"))) sawSavina = true;
            if (txt.contains(QStringLiteral("Thigh High Boots"))) sawUnapprovedBoot = true;
        }
        require(sawCoat && sawSavina && !sawUnapprovedBoot,
                "Story Video Generation strictly lists ONLY selected products (approved Amazon + manual Coat)");

        // Quick search in WidgetStoryStudio finds the manual Coat
        storySearch->setText(QStringLiteral("Coat"));
        QApplication::processEvents();
        require(prodList->count() == 2 && prodList->item(1)->text().contains(QStringLiteral("Camel Wool Trench Coat")),
                "WidgetStoryStudio search bar filters selected list cleanly");

        // Verify manual Coat + Amazon selection survive BOTH disk reload AND Amazon catalog re-import!
        require(reloaded.replaceProducts(fullImport.products, source.path()), "re-import Amazon catalog");
        ResearchStore reloadedAfterImport(wsExplicitPath);
        require(reloadedAfterImport.selectedProducts().size() == 2
                    && reloadedAfterImport.unselectedAmazonProducts().size() == 1
                    && !reloadedAfterImport.product(coatId).isEmpty()
                    && reloadedAfterImport.isProductCurated(savinaId),
                "Manual Coat product and Amazon product selection survive catalog re-import and disk reload");
    }

    // 6. Auto-inference from existing research profiles when Workspace/Brand is unset
    const QString wsInferPath = base.filePath(QStringLiteral("ws_infer"));
    {
        ResearchStore inferStore(wsInferPath);
        const QString accId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        require(inferStore.setProfile(accId, QJsonObject{
            {QStringLiteral("brands"), QJsonArray{QStringLiteral("Pradize")}},
            {QStringLiteral("categories"), QJsonArray{QStringLiteral("SHOES"), QStringLiteral("BOOT")}}
        }), "seed single-brand profile");
        require(inferStore.replaceProducts(fullImport.products, source.path()), "seed unfiltered products");
        require(inferStore.products().size() == 4, "before inference, all 4 products visible");
        require(inferStore.autoInferWorkspaceScopeFromProfilesIfUnset(),
                "autoInferWorkspaceScopeFromProfilesIfUnset adopts unique profile brand + categories");
        require(inferStore.workspaceBrand() == QLatin1String("Pradize")
                    && inferStore.workspaceCategories().size() == 2
                    && inferStore.products().size() == 2,
                "auto-inferred scope locks workspace to Pradize footwear");
        require(!inferStore.autoInferWorkspaceScopeFromProfilesIfUnset(),
                "autoInferWorkspaceScopeFromProfilesIfUnset is idempotent once configured");
    }

    std::cout << "Workspace single-brand scope, optional default categories & Pricing-style ProductFilterWidget checks passed.\n";
}

static void checkContinuousOvernightNoPause(const QDir &root)
{
    using namespace Storytelling;
    const QDir workDir(root.filePath(QStringLiteral("overnight_no_pause_checks")));
    workDir.mkpath(QStringLiteral("."));

    // Mock image CLI: always writes a valid 9:16 PNG and records call counts per filename.
    const QString imgCountLog = workDir.filePath(QStringLiteral("img_calls.log"));
    const QString imgScript = workDir.filePath(QStringLiteral("mock_img.py"));
    writeFile(imgScript, QStringLiteral(
        "import os, re, sys\n"
        "from PIL import Image\n"
        "prompt = sys.stdin.read()\n"
        "m = re.search(r\"as exactly '([^']+\\.png)'\", prompt)\n"
        "if not m:\n"
        "    sys.exit(1)\n"
        "fname = m.group(1)\n"
        "with open(%1, 'a', encoding='utf-8') as lf:\n"
        "    lf.write(fname + '\\n')\n"
        "img = Image.frombytes('RGB', (180, 320), os.urandom(180 * 320 * 3))\n"
        "img.save(os.path.join(os.getcwd(), fname))\n"
        "print(fname)\n").arg(QStringLiteral("'") + imgCountLog + QStringLiteral("'")).toUtf8());

    // Mock Visual QA & Storyboard critic CLI:
    // - S01: always returns minor polish note (should accept on attempt 2, NOT waste 4 attempts!)
    // - S02: always returns critical defect (tests cast-locked simplification on attempts 2 & 3, and non-blocking fallback after attempt 4!)
    // - S03: exits non-zero (unavailable QA response — must NOT pause Continuous Mode when PNG exists!)
    // - Storyboard review: always returns a remaining fix on Pass 1 & Pass 2 (must NOT pause Continuous Mode!)
    const QString simplifyLog = workDir.filePath(QStringLiteral("simplify_prompts.log"));
    const QString qaScript = workDir.filePath(QStringLiteral("mock_qa.py"));
    writeFile(qaScript, QStringLiteral(
        "import json, os, re, sys\n"
        "prompt = sys.stdin.read()\n"
        "if 'SIMPLIFY ONLY THE VISUAL BLOCKING' in prompt:\n"
        "    with open(%1, 'a', encoding='utf-8') as sf:\n"
        "        sf.write(prompt + '\\n===END===\\n')\n"
        "    print(json.dumps({'startFramePrompt': 'Clean waist-up frame with Julia, Leo mother, and Leo father in plaza.', 'videoPrompt': 'Smooth reaction beat.'}))\n"
        "    sys.exit(0)\n"
        "if 'STORYBOARD SEQUENCE REVIEW' in prompt:\n"
        "    res = {'ok': False, 'fixes': [{'id': 'S01', 'type': 'motion', 'fix': 'Look up during the line'}, {'id': 'S03', 'type': 'frame', 'fix': 'Restore the navy jacket'}], 'summary': 'Minor polish'}\n"
        "    m = re.search(r\"'(board_[^']+\\.json)'\", prompt)\n"
        "    if m:\n"
        "        with open(os.path.join(os.getcwd(), m.group(1)), 'w', encoding='utf-8') as f: json.dump(res, f)\n"
        "    print(json.dumps(res))\n"
        "    sys.exit(0)\n"
        "if 'Inspect generated keyframe' in prompt:\n"
        "    if \"Inspect generated keyframe 'S01_start.png'\" in prompt:\n"
        "        print(json.dumps({'ok': False, 'severity': 'minor', 'fix': 'Give ring rectangular stone'}))\n"
        "        sys.exit(0)\n"
        "    if \"Inspect generated keyframe 'S02_start.png'\" in prompt:\n"
        "        print(json.dumps({'ok': False, 'severity': 'critical', 'fix': 'Angle still cluttered'}))\n"
        "        sys.exit(0)\n"
        "    if \"Inspect generated keyframe 'S03_start.png'\" in prompt:\n"
        "        sys.exit(1)\n"
        "print(json.dumps({'status': 'APPROVED', 'productAccuracy': 95, 'characterConsistency': 95, 'motionQuality': 95, 'narrativeExecution': 95, 'defects': [], 'repairAction': 'APPROVE', 'trimToSec': 0.0, 'repairInstruction': '', 'summary': 'OK'}))\n"
        ).arg(QStringLiteral("'") + simplifyLog + QStringLiteral("'")).toUtf8());

    class ScriptCli final : public AbstractCli
    {
    public:
        QString script;
        bool imgCap = false;
        QString getName() const override { return imgCap ? QStringLiteral("Overnight Img CLI") : QStringLiteral("Overnight QA CLI"); }
        QString getDescription() const override { return QStringLiteral("Overnight test CLI"); }
        bool canGenSvg() const override { return false; }
        bool canGenImages() const override { return imgCap; }
        bool canGenVideosFromText() const override { return false; }
        bool canGenVideoFromImages() const override { return false; }
        QString getExecutable() const override { return QStandardPaths::findExecutable(QStringLiteral("python3")); }
        QStringList promptArgs() const override { return {script}; }
    };
    ScriptCli imgCli, qaCli;
    imgCli.script = imgScript;
    imgCli.imgCap = true;
    qaCli.script = qaScript;

    class OvernightFlowGen final : public AbstractVideoGenerator
    {
    public:
        using AbstractVideoGenerator::runGeneratorScript;
        mutable int failAt = -1;
        QString transportError;
        mutable int generatedCount = 0;
        mutable QStringList prompts;
        mutable int audioFailures = 0;
        double duration = 1.2;
        QString getId() const override { return QStringLiteral("overnight-flow-fake"); }
        QString getName() const override { return QStringLiteral("Overnight Flow Fake"); }
        Capabilities capabilities() const override
        {
            Capabilities c;
            c.supportsSubjectReferenceImages = true;
            c.supportsStartEndFrames = true;
            c.supportsStrictFirstFrameLock = true;
            return c;
        }
        QCoro::Task<Result> generate(const QString &prompt, const QStringList &, const QString &outputDir, const QVariantMap &) const override
        {
            prompts.append(prompt);
            if (audioFailures > 0)
            {
                --audioFailures;
                Result failed;
                failed.promptSubmitted = true;
                failed.failureKind = "audio";
                failed.errorMessage = "Google Flow audio generation failed.";
                co_return failed;
            }
            if (generatedCount == failAt)
            {
                failAt = -1;
                Result failed;
                failed.retryable = false;
                failed.failureKind = transportError;
                failed.errorMessage = "Test upload failure";
                co_return failed;
            }
            ++generatedCount;
            co_await QCoro::sleepFor(std::chrono::milliseconds(5));
            QDir().mkpath(outputDir);
            const QString outMp4 = QDir(outputDir).filePath(QStringLiteral("ov_%1.mp4").arg(generatedCount));
            const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
            QProcess proc;
            proc.start(ffmpeg, {
                QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"),
                QStringLiteral("-f"), QStringLiteral("lavfi"),
                QStringLiteral("-i"), QStringLiteral("color=c=0x1e293b:s=160x288:r=15:d=%1").arg(duration),
                QStringLiteral("-c:v"), QStringLiteral("libx264"), QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
                outMp4
            });
            proc.waitForFinished(10000);
            Result r;
            r.videoPath = outMp4;
            r.promptSubmitted = true;
            co_return r;
        }
    };
    OvernightFlowGen ovFlow;
    {
        // Real Qt/Python pipe, no network or account. The observer must not
        // leak into saved recipes. A heartbeat is never a final result.
        const auto script = workDir.filePath("verification_fixture.py");
        writeFile(script, QByteArray(R"PY(
import sys,json,time,os
for line in sys.stdin:
    r=json.loads(line)
    assert '_workerObserver' not in r['settings']
    control=r['controlDir']
    assert os.path.isdir(control)
    print(json.dumps(dict(workerEvent='waiting',message='login')),flush=True)
    print(json.dumps(dict(workerEvent='waiting',message='')),flush=True)
    if r['settings']['stop']:
        for _ in range(100):
            if not os.path.isdir(control): break
            time.sleep(.02)
        assert not os.path.isdir(control)
        print(json.dumps(dict(failureKind='interrupted',retryable=False)),flush=True)
    else:
        print(json.dumps(dict(workerEvent='resumed',message='resumed')),flush=True)
        print(json.dumps(dict(error='complete',retryable=False)),flush=True)
)PY"));
        for (const bool stop : {false, true})
        {
            QStringList events;
            AbstractVideoGenerator::WorkerObserver observe = [&](const QString &event) {
                if (!event.isEmpty()) events << event;
                return !stop || events.isEmpty();
            };
            const QVariantMap settings{{"_workerObserver", QVariant::fromValue(observe)}, {"stop", stop}};
            const auto response = awaitMedia(ovFlow.runGeneratorScript(script, "test", {}, workDir.absolutePath(), settings));
            require(stop ? (events == QStringList{"login"} && response.failureKind == "interrupted")
                         : (events == QStringList{"login", "resumed"} && response.errorMessage == "complete"),
                    "Verification heartbeats preserve the pending request and Stop interrupts the wait");
            require(!readFile(workDir.filePath("generation_config.json")).contains("_workerObserver"),
                    "No session controls in saved recipes");
        }
        ovFlow.stopWorker();
    }
    AbstractVideoGenerator::Recorder recOv(&ovFlow);

    // Build a valid 3-part StoryArc drama so _reviewStoryboard also runs!
    StoryProductionState st;
    st.templateId = QStringLiteral("dramabox_long_microdrama");
    st.generatorId = ovFlow.getId();
    st.deliveryParts = 3;
    st.upgradeOverlay.enabled = false;
    st.bible.characterDescription = QStringLiteral("Julia");
    st.bible.locationDescription = QStringLiteral("Plaza");
    st.bible.beforeOutfitDescription = QStringLiteral("Casual");
    st.bible.afterOutfitDescription = QStringLiteral("Coat");
    st.bible.characterApproved = true;
    st.bible.characterImagePath = workDir.filePath(QStringLiteral("bible_char.png"));
    {
        QImage ch(64, 64, QImage::Format_RGB32);
        ch.fill(Qt::darkGray);
        require(ch.save(st.bible.characterImagePath), "save mock bible_char.png");
    }
    auto mkActor = [&](const QString &id, const QString &name, const QString &role) {
        StoryCharacter c;
        c.characterId = id;
        c.name = name;
        c.role = role;
        c.appearanceDescription = name;
        c.approved = true;
        c.referenceImagePath = st.bible.characterImagePath;
        return c;
    };
    st.bible.cast = {
        mkActor(QStringLiteral("heroine"), QStringLiteral("Julia"), QStringLiteral("protagonist")),
        mkActor(QStringLiteral("leo_mother"), QStringLiteral("Leo Mother"), QStringLiteral("antagonist")),
        mkActor(QStringLiteral("leo_father"), QStringLiteral("Leo Father"), QStringLiteral("antagonist")),
    };
    StoryLocation loc;
    loc.locationId = QStringLiteral("loc_plaza");
    loc.name = QStringLiteral("Plaza");
    loc.visualDescription = QStringLiteral("Plaza");
    loc.approved = true;
    loc.referenceImagePath = st.bible.characterImagePath;
    st.bible.locations = {loc};
    StoryOutfitLook lk;
    lk.lookId = QStringLiteral("before");
    lk.dayLabel = QStringLiteral("Day 1");
    lk.outfitDescription = QStringLiteral("Casual");
    st.bible.outfitLooks = {lk};
    st.scriptScore.openingHook = 9;
    st.scriptScore.curiosityRetention = 9;
    st.scriptScore.emotionalTransformation = 9;
    st.scriptScore.originality = 8;
    st.scriptScore.causality = 9;
    st.scriptScore.payoff = 9;
    st.scriptScore.productDesirability = 8;
    st.scriptScore.shareability = 8;
    st.scriptScore.productionFeasibility = 9;
    st.scriptScore.recomputeWeightedTotal();

    const QJsonObject b1{{QStringLiteral("id"), QStringLiteral("B1")}, {QStringLiteral("event"), QStringLiteral("Julia notices")}, {QStringLiteral("learns"), QJsonArray{QStringLiteral("heroine.clue")}}, {QStringLiteral("opens"), QJsonArray{QStringLiteral("Q_MAIN"), QStringLiteral("Q1")}}};
    const QJsonObject b2{{QStringLiteral("id"), QStringLiteral("B2")}, {QStringLiteral("event"), QStringLiteral("Parents react")}, {QStringLiteral("requires"), QJsonArray{QStringLiteral("heroine.clue")}}, {QStringLiteral("answers"), QJsonArray{QStringLiteral("Q1")}}};
    const QJsonObject b3{{QStringLiteral("id"), QStringLiteral("B3")}, {QStringLiteral("event"), QStringLiteral("Part 1 cliffhanger")}, {QStringLiteral("opens"), QJsonArray{QStringLiteral("Q_C1")}}};
    const QJsonObject b4{{QStringLiteral("id"), QStringLiteral("B4")}, {QStringLiteral("event"), QStringLiteral("Part 2 answer")}, {QStringLiteral("answers"), QJsonArray{QStringLiteral("Q_C1")}}, {QStringLiteral("opens"), QJsonArray{QStringLiteral("Q_C2")}}};
    const QJsonObject b5{{QStringLiteral("id"), QStringLiteral("B5")}, {QStringLiteral("event"), QStringLiteral("Part 3 payoff")}, {QStringLiteral("answers"), QJsonArray{QStringLiteral("Q_C2"), QStringLiteral("Q_MAIN")}}};
    st.storyArc = QJsonObject{
        {QStringLiteral("runId"), QStringLiteral("00000000-0000-0000-0000-000000000001")},
        {QStringLiteral("ending"), QStringLiteral("She stands tall")},
        {QStringLiteral("decision"), QStringLiteral("Refuses")},
        {QStringLiteral("mainQuestionId"), QStringLiteral("Q_MAIN")},
        {QStringLiteral("questions"), QJsonObject{
            {QStringLiteral("Q_MAIN"), QStringLiteral("Main?")},
            {QStringLiteral("Q1"), QStringLiteral("Local 1?")},
            {QStringLiteral("Q_C1"), QStringLiteral("Cliff 1?")},
            {QStringLiteral("Q_C2"), QStringLiteral("Cliff 2?")},
        }},
        {QStringLiteral("chapters"), QJsonArray{
            QJsonObject{{QStringLiteral("day"), QStringLiteral("D1")}, {QStringLiteral("hook"), QStringLiteral("H1")}, {QStringLiteral("description"), QStringLiteral("D1")}, {QStringLiteral("cliffhanger"), QStringLiteral("C1")}, {QStringLiteral("cliffhangerId"), QStringLiteral("Q_C1")}, {QStringLiteral("upgradeProductId"), QString{}}, {QStringLiteral("beats"), QJsonArray{b1, b2, b3}}},
            QJsonObject{{QStringLiteral("day"), QStringLiteral("D2")}, {QStringLiteral("hook"), QStringLiteral("H2")}, {QStringLiteral("description"), QStringLiteral("D2")}, {QStringLiteral("cliffhanger"), QStringLiteral("C2")}, {QStringLiteral("cliffhangerId"), QStringLiteral("Q_C2")}, {QStringLiteral("upgradeProductId"), QString{}}, {QStringLiteral("beats"), QJsonArray{b4}}},
            QJsonObject{{QStringLiteral("day"), QStringLiteral("D3")}, {QStringLiteral("hook"), QStringLiteral("H3")}, {QStringLiteral("description"), QStringLiteral("D3")}, {QStringLiteral("cliffhanger"), QString{}}, {QStringLiteral("cliffhangerId"), QString{}}, {QStringLiteral("upgradeProductId"), QString{}}, {QStringLiteral("beats"), QJsonArray{b5}}},
        }},
    };

    auto mkShot = [&](const QString &sid, int part, const QString &beatId, const QStringList &actors) {
        ShotContract s;
        s.shotId = sid;
        s.partNumber = part;
        s.locationId = QStringLiteral("loc_plaza");
        s.outfitLookId = QStringLiteral("before");
        s.narrativeFunction = QStringLiteral("reversal");
        s.generationMode = QStringLiteral("frames_to_video");
        s.generationDurationSec = 6;
        s.targetEditDurationSec = 6.0;
        s.sceneSummary = QStringLiteral("Scene %1").arg(sid);
        s.startFramePrompt = QStringLiteral("Start frame for %1").arg(sid);
        s.videoPrompt = QStringLiteral("Motion for %1").arg(sid);
        s.characterIds = actors;
        QJsonArray atStartArr;
        QJsonObject emObj;
        for (const QString &a : actors)
        {
            atStartArr.append(a);
            emObj.insert(a, QStringLiteral("calm -> alert"));
        }
        s.direction = QJsonObject{
            {QStringLiteral("beat"), beatId},
            {QStringLiteral("atStart"), atStartArr},
            {QStringLiteral("enter"), QJsonArray{}},
            {QStringLiteral("emotions"), emObj},
            {QStringLiteral("cause"), QStringLiteral("trigger")},
        };
        return s;
    };
    st.shots = {
        mkShot(QStringLiteral("S01"), 1, QStringLiteral("B1"), {QStringLiteral("heroine")}),
        mkShot(QStringLiteral("S02"), 1, QStringLiteral("B2"), {QStringLiteral("heroine"), QStringLiteral("leo_mother"), QStringLiteral("leo_father")}),
        mkShot(QStringLiteral("S03"), 1, QStringLiteral("B3"), {QStringLiteral("heroine")}),
    };
    require(Development::validateArc(st.storyArc).isEmpty(), "Overnight test arc is valid");
    require(Development::validatePart(st, 1).isEmpty(), "Overnight test Part 1 is valid");

    auto tooShort = st.storyArc;
    tooShort.insert("minimumDurationSec", 300);
    require(!Development::validateArc(tooShort).isEmpty(),
            "A short three-part screenplay must return for expansion before directing");
    auto strict = st;
    strict.storyArc.insert(QStringLiteral("directionVersion"), 1);
    require(!Development::validatePart(strict, 1).isEmpty(),
            "Split three people into separate angles before production");
    strict.shots[1] = mkShot("S02", 1, "B2", {"heroine", "leo_mother"});
    require(Development::validatePart(strict, 1).isEmpty(), "Quiet two-person exchange is filmable");
    strict.shots[1].videoPrompt = "A crowded subway passes behind her. Leo plays on a giant monitor.";
    require(!Development::validatePart(strict, 1).isEmpty(), "Reject busy scenery even with only two declared actors");

    for (const auto text : {"Leo plays on a wall screen.", "A tram passes behind Julia.",
                            "She hands him the ring.", "He lifts the boy into a hug.",
                            "The studio audience rises.", "Two actors with a crowd in the window."})
        require(!Direction::visualRisk(text).isEmpty(), "Complex staging blocked");
    require(Direction::visualRisk("A still close-up, no screens, trains or crowd. Off-camera audience laughs.").isEmpty()
            && Direction::visualRisk("Voice off screen. Crowd heard off camera. Screen left.").isEmpty(),
            "Sound, directions and visual exclusions do not add visible people");
    require(Direction::visualRisk("Julia lifts her eyes and holds his gaze. She lifts her chin a fraction.").isEmpty()
            && Direction::visualRisk("Then lift her eyeline slightly to Leo's eyes.").isEmpty()
            && Direction::visualRisk("Keep the phone display hidden. Cut without a reply, screen or button gesture.").isEmpty()
            && !Direction::visualRisk("He lifts her off the ground.").isEmpty()
            && !Direction::visualRisk("She lifts her eyes to a giant screen.").isEmpty()
            && !Direction::visualRisk("Phone display hidden, then a live screen appears.").isEmpty(),
            "Distinguish ordinary facial movements and hidden displays from actual lifts and visible screens");
    QJsonObject unsafeBible{{"productionBible", QJsonObject{{"locations", QJsonArray{
        QJsonObject{{"name", "Plaza"}, {"visualDescription", "Tram, commuters and a giant LED display."}}}}}}};
    Direction::simplifyLocations(unsafeBible);
    const auto location = unsafeBible.value("productionBible").toObject().value("locations").toArray().first().toObject();
    require(location.value("visualDescription").toString().contains("matte wall"), "Replace the shared plaza reference");
    require(Direction::visualRisk("No additional actions, people, dialogue, text or screens.").isEmpty()
            && Direction::visualRisk("No additional people, gestures, dialogue, text or screens.").isEmpty()
            && Direction::visualRisk("Fixed camera, no additional people, gestures, dialogue, text or screens.").isEmpty()
            && Direction::visualRisk("No people, props, scarves, flourishes, background chatter or screens.").isEmpty()
            && Direction::visualRisk("No people, gestures, text or screens, then a moving car enters.") == "moving car"
            && Direction::visualRisk("No mirrors, a train arrives and a screen lights up.") == "train"
            && Direction::visualRisk("No dialogue, but a crowd gathers.") == "crowd"
            && Direction::visualRisk("No additional actions, people, dialogue, text or screens. A train passes.") == "train"
            && Direction::visualRisk("No visible people, traffic or door movement.").isEmpty()
            && Direction::visualRisk("No dialogue, but a giant screen lights up.") == "screen",
            "S20B: a negative list must not discard a valid motion rewrite or hide actual staging risks");
    auto reveal = mkShot("S02", 1, "B2", {"heroine"});
    auto question = reveal;
    question.spokenDialogue = "Who’s that woman?";
    question.targetEditDurationSec = 4;
    Direction::budget(question);
    require(question.targetEditDurationSec == 4 && question.generationDurationSec == 6,
            "Keep a four-second spoken edit when the generator requires a six-second take");
    question.videoPath = "/tmp/question.mp4";
    question.state = "APPROVED";
    question.attemptsUsed = 1;
    ShotReview speech;
    speech.attempt = 1;
    speech.status = "APPROVED";
    speech.subtitleSource = "question.mp4";
    speech.subtitleCues = {QJsonObject{{"startSec", 1.0}, {"endSec", 3.7}, {"text", question.spokenDialogue}}};
    question.reviews = {speech};
    require(Development::verifiedSpokenCut(question) == 0., "Keep the original if speech is unverified");
    question.reviews.last().performance = {{"audioChecked", true}, {"actionEndSec", 3.5}};
    require(Development::verifiedSpokenCut(question) == 4., "Trim only the idle tail after the verified ending");
    auto repair = question;
    repair.state = "UNDER_REVIEW";
    auto &request = repair.reviews.last();
    request.status = "REJECTED";
    request.repairAction = "TRIM_END";
    request.trimToSec = 4;
    request.performance.insert("actionEndSec", 4);
    request.performance.insert("complete", true);
    request.defects.append(ShotDefect{"FREEZE_FRAME", "MAJOR", 4, 6});
    require(Development::canTrimSpokenTake(repair), "Use the requested four-second cut before buying another take");
    request.defects.first().severity = "CRITICAL";
    require(Development::canTrimSpokenTake(repair), "A documented tail-only defect can be removed for fresh QA");
    request.defects.first().endSec = 0;
    require(!Development::canTrimSpokenTake(repair), "Reject a critical defect with unknown bounds");
    request.defects.first().endSec = 6;
    request.defects.first().severity = "MAJOR";
    request.defects.first().startSec = 3.9;
    require(!Development::canTrimSpokenTake(repair), "Do not leave a major defect in the cut");
    request.defects.first().startSec = 4;
    request.performance.insert("audioChecked", false);
    require(!Development::canTrimSpokenTake(repair), "Require verified audio even with an explicit trim request");
    request.performance.insert("audioChecked", true);
    request.subtitleCues = {QJsonObject{{"startSec", 1.0}, {"endSec", 3.95}, {"text", question.spokenDialogue}}};
    require(!Development::canTrimSpokenTake(repair), "Leave room after the last word");
    question.reviews.last().performance.insert("actionEndSec", 4.8);
    require(Development::verifiedSpokenCut(question) >= 4.9, "Wait for a late action");
    question.reviews.last().subtitleCues = {QJsonObject{{"startSec", 1.0}, {"endSec", 5.2}, {"text", question.spokenDialogue}}};
    require(Development::verifiedSpokenCut(question) >= 5.39, "Include a late final word with a safety margin");
    question.attemptsUsed = 2;
    require(Development::verifiedSpokenCut(question) == 0., "Never trim using the previous take's measurements");
    reveal.spokenDialogue = "Julia, let me introduce you to Amenda, my soon to be wife.";
    reveal.speakerMode = "off_camera";
    reveal.direction.insert("emotion", "betrayal");
    reveal.direction.insert("listener", "heroine");
    reveal.direction.insert("trigger", "wife");
    reveal.direction.insert("change", "Her smile falters.");
    reveal.direction.insert("holdSec", 0.1);
    require(!Direction::issues(reveal).isEmpty(), "Six seconds cuts off the betrayal reaction");
    Direction::budget(reveal);
    require(reveal.generationDurationSec == 8 && reveal.direction.value("holdSec").toDouble() == 2
            && Direction::issues(reveal).isEmpty(), "Reserve two seconds after the last word");
    auto lite = reveal;
    lite.generationDurationSec = 7;
    lite.targetEditDurationSec = 7;
    lite.spokenDialogue = "My future wife.";
    Direction::budget(lite, "Veo 3.1 - Lite [Lower Priority]");
    require(lite.generationDurationSec == 8, "Round Lite up to a supported length");
    lite.spokenDialogue = "Julia, this is the woman I told my mother I would marry at the hotel last Thursday.";
    Direction::budget(lite, "Veo 3.1 - Lite");
    require(!Direction::issues(lite).isEmpty(), "Request a reverse angle when Lite cannot fit the reaction");
    QJsonObject perf{{"triggerSec", 4.}, {"reactionSec", 3.}, {"responseEndSec", 6.3}, {"visible", true}, {"complete", true}};
    require(!Direction::performanceIssue(reveal, perf, 8).isEmpty(), "Reject anticipation");
    auto smile = reveal;
    smile.speakerId = "daniel";
    smile.speakerMode = "on_camera";
    smile.direction.insert("emotion", "romance");
    smile.direction.insert("listener", "daniel");
    smile.direction.insert("timing", "under");
    smile.direction.insert("holdSec", 2.3);
    QJsonObject reply{{"triggerSec", 6.04}, {"reactionSec", 5.63}, {"responseEndSec", 7.96},
                      {"audioChecked", true}, {"visible", true}, {"complete", true}};
    require(Direction::performanceIssue(smile, reply, 8).isEmpty(), "A speaker may smile just before their own romantic words");
    require(!Direction::performanceIssue(reveal, reply, 8).isEmpty(), "A betrayal still requires its cue");
    smile.direction.insert("listener", "heroine");
    require(!Direction::performanceIssue(smile, reply, 8).isEmpty(), "Listeners cannot anticipate a romantic line");
    smile.direction.insert("listener", "daniel");
    reply.insert("responseEndSec", 7.);
    require(!Direction::performanceIssue(smile, reply, 8).isEmpty(), "Protect the full reaction hold");
    reply.insert("responseEndSec", 7.96);
    reply.insert("triggerSec", 6.45);
    require(!Direction::performanceIssue(smile, reply, 8).isEmpty(), "Reject a substantially early smile");
    perf.insert("reactionSec", 4.2);
    require(!Direction::performanceIssue(reveal, perf, 4.3).isEmpty(), "Reject a cut hiding the listener");
    reveal.direction.insert("timing", "under");
    reveal.direction.insert("cueSec", 4.);
    require(Direction::performanceIssue(reveal, perf, 6.5).isEmpty(), "Allow a response under the remaining speech");
    ShotReview measured;
    measured.performance = perf;
    require(ShotReview::fromJson(measured.toJson()).performance == perf, "Keep measured performance after restart");
    measured.subtitleSource = "test.mp4";
    measured.subtitleCues = {QJsonObject{{"startSec", 0.1}, {"endSec", 5.}, {"text", "My wife."}}};
    reveal.videoPath = "/test.mp4";
    reveal.reviews = {measured};
    const auto protectedCue = Development::timedSubtitles(reveal, "My wife.", 6, 0);
    require(!protectedCue.isEmpty() && protectedCue.first().startSec == 4., "Do not subtitle wife before the trigger");

    StoryProductionWorkflow wf;
    wf.setManifestPath(workDir.filePath(QStringLiteral("story_production.json")));
    wf.setState(st);
    QStringList pausedReasons;
    QObject::connect(&wf, &StoryProductionWorkflow::paused, &wf, [&](const QString &r) { pausedReasons << r; });

    // 1. Continuous generateAssets must NEVER pause on minor (S01), repeated critical (S02), or unavailable QA (S03)!
    const bool assetsOk = awaitMedia(wf.generateAssets(
        workDir.absolutePath(), &imgCli, &qaCli, /*forceRegenerate=*/false, /*onlyShotIndex=*/-1,
        /*onlyPartNumber=*/1, /*continueOnEscalation=*/true));
    require(assetsOk, "Continuous generateAssets succeeds without stalling on minor/critical/unavailable QA");
    require(pausedReasons.isEmpty(), "Continuous generateAssets emits ZERO paused signals");
    require(wf.state().shots[0].startFrameApproved && wf.state().shots[1].startFrameApproved && wf.state().shots[2].startFrameApproved,
            "All 3 Part 1 keyframes are ready for production");

    // Verify S01 (minor) took exactly 2 attempts (not 4!), S02 (critical) took 4 attempts, S03 (QA down) took 1 attempt!
    const QStringList imgLines = QString::fromUtf8(readFile(imgCountLog)).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    require(imgLines.count(QStringLiteral("S01_start.png")) == 2,
            "Minor keyframe nitpick accepts on attempt 2 (does NOT waste 4 attempts)");
    require(imgLines.count(QStringLiteral("S02_start.png")) == 4,
            "Critical keyframe defect retries up to 4 attempts with auto-simplification");
    require(imgLines.count(QStringLiteral("S03_start.png")) == 1,
            "Unavailable QA keeps valid PNG in Continuous Mode without retrying or pausing");

    // Verify cast-locked simplification preserved ALL atStart actors for S02!
    const QString simpText = QString::fromUtf8(readFile(simplifyLog));
    require(simpText.contains(QStringLiteral("MANDATORY FRAME-ZERO CAST LOCK"))
                && simpText.contains(QStringLiteral("Julia (heroine)"))
                && simpText.contains(QStringLiteral("Leo Mother (leo_mother)"))
                && simpText.contains(QStringLiteral("Leo Father (leo_father)")),
            "Auto-simplification locks every atStart cast member so it can never drop actors into a solo shot");

    // 2. Continuous runPartProduction must NOT pause on Storyboard Pass 2 remaining fixes — must produce ALL 3 clips!
    const bool part1Ok = awaitMedia(wf.runPartProduction(
        1, workDir.absolutePath(), nullptr, &qaCli, &imgCli,
        /*respectHumanGate=*/false, /*continueOnEscalation=*/true));
    require(part1Ok, "Continuous runPartProduction proceeds past Storyboard Pass 2 tweaks into video generation");
    require(pausedReasons.isEmpty(), "Continuous runPartProduction emits ZERO paused signals");
    const auto afterBoard = QString::fromUtf8(readFile(imgCountLog)).split('\n', Qt::SkipEmptyParts);
    require(afterBoard.count("S01_start.png") == 2 && afterBoard.count("S03_start.png") == 2,
            "Only frame corrections trigger a storyboard image rebuild");
    require(ovFlow.generatedCount == 3, "All 3 Part 1 video clips generated end-to-end without overnight pause");

    // Simulate closing Studio after the paid clip was saved, before its review finished.
    auto &pending = wf.state().shots[0];
    const auto savedClip = pending.videoPath;
    const int billedAttempts = wf.state().totalGenerationAttempts;
    pending.state = "UNDER_REVIEW";
    pending.maxAttempts = pending.attemptsUsed;
    pending.reviews.clear();
    require(awaitMedia(wf.produceSingleShot(0, workDir.absolutePath(), nullptr, &qaCli, &imgCli, false))
            && pending.state == "APPROVED" && pending.reviews.size() == 1
            && pending.videoPath == savedClip && ovFlow.generatedCount == 3
            && wf.state().totalGenerationAttempts == billedAttempts,
            "Resume review of the saved final attempt without another paid submission");

    writeFile(qaScript, QByteArray(R"PY(
import sys,json
text=sys.stdin.read()
bad='attempt #1 ' not in text
print(json.dumps(dict(status='REJECTED',productAccuracy=95,characterConsistency=40 if bad else 86,
                     motionQuality=44 if bad else 78,narrativeExecution=52 if bad else 56,
                     defects=[dict(code='CHARACTER_DRIFT',severity='CRITICAL')]*(2 if bad else 1),
                     repairAction='RETRY_SAME',summary='Duplicated character' if bad else 'Missed entrance cue')))
)PY"));
    wf.state().shots[1].maxAttempts = 2;
    require(!awaitMedia(wf.produceSingleShot(1, workDir.absolutePath(), nullptr, &qaCli, &imgCli, true)),
            "Rejected takes cannot be promoted to approval");
    const auto &flagged = wf.state().shots.at(1);
    require(flagged.state == "ESCALATED" && flagged.reviews.size() == 2
            && flagged.effectiveClipPath().contains("attempt_1/") && QFileInfo::exists(flagged.lastFrameImagePath),
            "Use the strongest rejected take for preview and continuity when a later repair is worse");

    auto captioned = flagged;
    captioned.reviews.first().subtitleCues = {
        QJsonObject{{"startSec", 1.0}, {"endSec", 2.5}, {"text", "This is"}},
        QJsonObject{{"startSec", 3.0}, {"endSec", 4.0}, {"text", "my wife."}}};
    captioned = ShotContract::fromJson(captioned.toJson());
    const auto cues = Development::timedSubtitles(captioned, "This is my wife.", 5, 10);
    require(cues.size() == 2 && cues.last().text == "my wife." && cues.last().startSec == 13,
            "Time a reveal to the selected take without displaying its ending in advance");
    require(Development::timedSubtitles(captioned, "Different text", 5, 10).isEmpty()
            && Development::timedSubtitles(captioned, "This is my wife.", 3, 10).isEmpty(),
            "Do not replace an edited subtitle or reuse timing beyond a shorter cut");

    // Exercise strict automation separately from the legacy overnight policy.
    strict.storyArc.insert("runId", "00000000-0000-0000-0000-000000000002");
    strict.shots[1] = mkShot("S02", 1, "B2", {"heroine", "leo_mother"});
    auto chapters = strict.storyArc.value("chapters").toArray();
    auto first = chapters.first().toObject();
    auto beats = first.value("beats").toArray();
    auto line = beats.first().toObject();
    line.insert("line", "Who is that woman?");
    line.insert("speakerId", "heroine");
    beats.replace(0, line);
    first.insert("beats", beats);
    chapters.replace(0, first);
    strict.storyArc.insert("chapters", chapters);
    strict.shots[0].spokenDialogue = strict.shots[0].subtitleText = "Who is that woman?";
    strict.shots[0].speakerId = "heroine";
    strict.dialogueLanguage = "English";
    ovFlow.duration = 4;
    auto &reaction = strict.shots[1];
    reaction.direction.insert("emotion", "surprise");
    reaction.direction.insert("trigger", "the answer");
    reaction.direction.insert("listener", "heroine");
    reaction.direction.insert("change", "Her smile slips.");
    reaction.targetEditDurationSec = 1.5;
    for (auto &shot : strict.shots) Direction::budget(shot);
    StoryProductionWorkflow guarded;
    guarded.setState(strict);
    guarded.setManifestPath(workDir.filePath("strict.json"));
    const int before = ovFlow.generatedCount;
    writeFile(qaScript, QByteArray(R"PY(
import sys,json
text=sys.stdin.read()
if 'STORYBOARD SEQUENCE REVIEW' in text:
    assert 'rough_part_1.mp4' in text
    print(json.dumps(dict(ok=False,fixes=[dict(id='S01',type='motion',fix='Show a clean listener angle.')],summary='Unsuitable staging')))
elif 'Inspect generated keyframe' in text:
    if 'S03_start.png' in text: sys.exit(1)
    print(json.dumps(dict(ok=True)))
else:
    print(json.dumps(dict(status='APPROVED',productAccuracy=95,characterConsistency=95,
        motionQuality=95,narrativeExecution=95,defects=[],repairAction='APPROVE',
        performance=dict(visible=True,complete=True,triggerSec=0.9,reactionSec=1.1,responseEndSec=2.4))))
)PY"));
    require(awaitMedia(guarded.generateAssets(workDir.absolutePath(), &imgCli, &qaCli, false, -1, 1, true))
            && !guarded.state().shots[2].startFrameApproved, "Unavailable QA cannot approve a new drama frame");
    require(!awaitMedia(guarded.produceSingleShot(2, workDir.absolutePath(), nullptr, &qaCli, &imgCli, false))
            && ovFlow.generatedCount == before, "Unverified shot costs zero video submissions");
    guarded.state().shots[1].direction.insert("emotions", QJsonObject{{"heroine","calm -> alert at a passing tram"},
                                                                      {"leo_mother","calm -> alert"}});
    require(!awaitMedia(guarded.produceSingleShot(1, workDir.absolutePath(), nullptr, &qaCli, &imgCli, false))
            && ovFlow.generatedCount == before, "Check the composed prompt before any video submission");
    guarded.state().shots[1].direction = strict.shots[1].direction;
    require(awaitMedia(guarded.runPartProduction(1, workDir.absolutePath(), nullptr, &qaCli, &imgCli, false, true)),
            "Continue with independent shots");
    const auto &verified = guarded.state();
    const auto assets = Development::productionDir(workDir.absolutePath(), verified).filePath("story_assets/");
    const auto timeline = QJsonDocument::fromJson(readFile(assets + "rough_part_1.json")).object();
    require(QFileInfo(assets + "rough_part_1.mp4").size() > 0 && timeline.value("duration").toDouble() == 7.5
            && timeline.value("shots").toArray().first().toObject().value("scratchSpeechSec").toDouble() > 0,
            "Local timed storyboard has real frames and measured temporary speech");
    require(!verified.shots[0].startFrameApproved && verified.shots[1].state == "APPROVED"
            && ovFlow.generatedCount == before + 1 && !Development::deliveryIssues(verified, 1).isEmpty(),
            "Only the independent verified shot reaches motion. No incomplete delivery");
    require(verified.shots[1].targetEditDurationSec >= 2.4 && verified.shots[1].attemptsUsed == 1,
            "Keep a late visible reaction from the paid source without a retry");

    guarded.state().enableSpokenDialogue = true;
    guarded.state().shots[0].startFrameApproved = true;
    guarded.state().shots[0].voiceDirection = "Fluent in front of an audience of one.";
    require(awaitMedia(guarded.produceSingleShot(0, workDir.absolutePath(), nullptr, &qaCli, &imgCli, true)),
            "Do not interpret voice delivery notes as visible staging");

    writeFile(qaScript, QByteArray(R"PY(
import sys,json,pathlib
text=sys.stdin.read()
marker=pathlib.Path('first_review_failed')
if not marker.exists():
    marker.touch()
    print('incomplete')
elif 'MOTION REPAIR EDITOR' in text:
    print(json.dumps(dict(videoPrompt='Locked camera. Julia lowers her gaze after the answer. No additional actions, people, dialogue, text or screens.')))
elif 'HUMAN FRAME CORRECTION' in text:
    print(json.dumps(dict(startFramePrompt='New reverse composition against the matte wall.',
        videoPrompt='Julia lowers her gaze and pauses in the closer angle.',propStart='Hands still.',propEnd='Unchanged.')))
elif 'Inspect generated keyframe' in text:
    print(json.dumps(dict(ok=True)))
else:
    ok='attempt #3 ' in text
    print(json.dumps(dict(status='APPROVED' if ok else 'REJECTED',productAccuracy=95,characterConsistency=95,
        motionQuality=95,narrativeExecution=95,defects=[],repairAction='APPROVE' if ok else 'RETRY_SAME',
        performance=dict(visible=True,complete=True,triggerSec=0.9,reactionSec=1.1,responseEndSec=2.4))))
)PY"));
    const int beforeRetry = ovFlow.generatedCount;
    guarded.state().shots[1].maxAttempts = 3;
    require(awaitMedia(guarded.produceSingleShot(1, workDir.absolutePath(), nullptr, &qaCli, &imgCli, true))
            && verified.shots[1].videoPrompt.contains("lowers her gaze")
            && verified.shots[1].reviews.size() == 3 && ovFlow.generatedCount == beforeRetry + 3
            && ovFlow.prompts.at(ovFlow.prompts.size()-2).contains("No additional actions")
            && ovFlow.prompts.last().contains("closer angle")
            && verified.shots[1].startFramePath.endsWith("_v1_start.png"),
            "Retry unreadable review on the same take, then let the reviewer direct the last paid attempt");

    // A resumed retry can point back at a previous prompt and the same image.
    // The guard must survive serialization, including a punctuation-only change.
    {
        StoryProductionWorkflow duplicate;
        auto saved = StoryProductionState::fromJson(verified.toJson());
        auto &retry = saved.shots[1];
        retry.state = "REPAIRING";
        retry.maxAttempts = retry.attemptsUsed + 1;
        retry.videoPrompt += " ... ";
        duplicate.setState(saved);
        const auto calls = ovFlow.prompts.size();
        require(!awaitMedia(duplicate.produceSingleShot(1, workDir.absolutePath(), nullptr, &qaCli, &imgCli, false))
                && ovFlow.prompts.size() == calls && duplicate.state().shots[1].lastError.contains("duplicate"),
                "A previously generated request cannot spend another credit on resume");
    }

    auto ready = verified;
    for (auto &shot : ready.shots)
    {
        shot.state = "APPROVED";
        shot.startFrameApproved = true;
        shot.videoPath = verified.shots[1].videoPath;
    }
    ready.shots[2].targetEditDurationSec = 4;
    ready.musicPreset = "none";
    const auto key = Development::deliveryKey(1);
    ready.assemblyRecords.insert(key, QJsonObject{{"path", ready.shots.first().videoPath}});
    guarded.setState(ready);
    require(Development::deliveryIssues(ready, 1).isEmpty(), "Test cut ready for final review");
    writeFile(qaScript, QByteArray(R"PY(
import sys,json,pathlib
text=sys.stdin.read()
marker=pathlib.Path('edited')
if 'COLD AUDIENCE viewer' in text:
    print(json.dumps(dict(audioChecked=True,perceivedStory='She learns the truth.')))
elif 'FINAL CUT REPAIR EDITOR' in text:
    marker.touch()
    print(json.dumps(dict(timingEdits=[dict(shotId='S03',endSec=3)])))
else:
    print(json.dumps(dict(alignmentScore=85,productClarityScore=86,brandRecallScore=84,
        emotionalImpactScore=90,passed=marker.exists(),suggestedEdits=['Shorten S03.'],
        timingEdits=[dict(shotId='S01',endSec=2),dict(shotId='S02',endSec=1.5)])))
)PY"));
    const auto finalReview = awaitMedia(guarded.reviewAndRepairCut(workDir.absolutePath(), &qaCli, 1, &qaCli));
    require(finalReview.completed && finalReview.passed && verified.shots[2].targetEditDurationSec == 3
            && verified.shots[0].targetEditDurationSec == ready.shots[0].targetEditDurationSec
            && verified.shots[1].targetEditDurationSec == ready.shots[1].targetEditDurationSec
            && QFileInfo(verified.part1VideoPath).size() > 0 && ovFlow.generatedCount == beforeRetry + 3,
            "Protect dialogue and measured reactions, reassemble silent edit and repeat blind review without paid takes");
    const auto approvedPreview = verified.part1VideoPath;
    writeFile(qaScript, QByteArray(R"PY(
import sys,json
text=sys.stdin.read()
if 'COLD AUDIENCE viewer' in text:
    print(json.dumps(dict(audioChecked=True,perceivedStory='The reveal is missing.')))
elif 'FINAL CUT REPAIR EDITOR' in text:
    print(json.dumps(dict(timingEdits=[],suggestedEdits=['S03 needs a visible response.'])))
else:
    print(json.dumps(dict(alignmentScore=55,productClarityScore=86,brandRecallScore=84,
        emotionalImpactScore=50,passed=False,timingEdits=[dict(shotId='S03',endSec=3.5)])))
)PY"));
    const auto unresolved = awaitMedia(guarded.reviewAndRepairCut(workDir.absolutePath(), &qaCli, 1, &qaCli));
    require(unresolved.completed && !unresolved.passed && verified.shots[2].targetEditDurationSec == 3
            && verified.part1VideoPath == approvedPreview && QFileInfo(approvedPreview).size() > 0
            && unresolved.suggestedEdits.contains("S03 needs a visible response.") && ovFlow.generatedCount == beforeRetry + 3,
            "Keep the original cut and concrete reviewer advice if re-editing does not resolve a defect");

    writeFile(qaScript, QByteArray(R"PY(
import sys,json,pathlib
text=sys.stdin.read()
if 'STORYBOARD SEQUENCE REVIEW' in text:
    print(json.dumps(dict(ok=True,fixes=[])))
else:
    marker=pathlib.Path('delayed_review')
    count=int(marker.read_text()) if marker.exists() else 0
    marker.write_text(str(count+1))
    if count<3: sys.exit(1)
    print(json.dumps(dict(status='APPROVED',productAccuracy=95,characterConsistency=95,
        motionQuality=95,narrativeExecution=95,defects=[],repairAction='APPROVE',
        performance=dict(visible=True,complete=True,triggerSec=0.9,reactionSec=1.1,responseEndSec=2.4))))
)PY"));
    guarded.setState(ready);
    guarded.state().shots[1].state = "UNDER_REVIEW";
    guarded.state().shots[1].reviews.clear();
    require(awaitMedia(guarded.runPartProduction(1, workDir.absolutePath(), nullptr, &qaCli, &imgCli, false, true))
            && verified.shots[1].state == "APPROVED" && ovFlow.generatedCount == beforeRetry + 3,
            "Revisit reviews that were unavailable after processing the other shots, even on the last paid take");

    {
        StoryProductionWorkflow retry;
        auto initial = ready;
        initial.shots[1].maxAttempts = 2;
        retry.setState(initial);
        const int submissions = ovFlow.generatedCount;
        writeFile(qaScript, QByteArray(R"PY(
import sys,json
text=sys.stdin.read()
if 'MOTION REPAIR EDITOR' in text:
    print(json.dumps(dict(videoPrompt='A crowd crosses the frame.')))
elif 'HUMAN FRAME CORRECTION' in text:
    print(json.dumps(dict(startFramePrompt='Reaction in profile by a matte wall.',
        videoPrompt='Julia turns in profile and lowers her gaze.',propStart='Hands still.',propEnd='Unchanged.')))
elif 'Inspect generated keyframe' in text:
    print(json.dumps(dict(ok=True)))
else:
    ok='attempt #2 ' in text
    print(json.dumps(dict(status='APPROVED' if ok else 'REJECTED',productAccuracy=95,characterConsistency=95,
        motionQuality=95,narrativeExecution=95,defects=[],repairAction='APPROVE' if ok else 'RETRY_SAME',
        performance=dict(visible=True,complete=True,triggerSec=0.9,reactionSec=1.1,responseEndSec=2.4))))
)PY"));
        require(awaitMedia(retry.produceSingleShot(1, workDir.filePath("first_repair"), nullptr, &qaCli, &imgCli, true))
                && retry.state().shots[1].videoPrompt.contains("turns in profile")
                && ovFlow.generatedCount == submissions + 2,
                "Invalid motion rewrites after take one immediately try a new frame within the take budget");
    }

    {
        const auto folder = workDir.filePath("all_parts");
        QDir().mkpath(folder);
        StoryProductionWorkflow series;
        auto initial = strict;
        initial.musicPreset = "none";
        initial.shots << mkShot("S04", 2, "B4", {"heroine"}) << mkShot("S05", 3, "B5", {"heroine"});
        for (auto &shot : initial.shots) Direction::budget(shot);
        series.setState(initial);
        series.setManifestPath(QDir(folder).filePath("story_production.json"));
        QStringList interruptions;
        QObject::connect(&series, &StoryProductionWorkflow::paused, &series,
                         [&](const QString &reason) { interruptions << reason; });
        const int submissions = ovFlow.generatedCount;
        writeFile(qaScript, QByteArray(R"PY(
import sys,json
text=sys.stdin.read()
if 'STORYBOARD SEQUENCE REVIEW' in text or 'Inspect generated keyframe' in text:
    print(json.dumps(dict(ok=True,fixes=[])))
else:
    print(json.dumps(dict(status='APPROVED',productAccuracy=95,characterConsistency=95,
        motionQuality=95,narrativeExecution=95,defects=[],repairAction='APPROVE',
        performance=dict(visible=True,complete=True,triggerSec=0.9,reactionSec=1.1,responseEndSec=2.4))))
)PY"));
        require(awaitMedia(series.generateAssets(folder, &imgCli, &qaCli, false, -1, 0, true)),
                "Generate the frames for all parts in one run");
        const auto complete = awaitMedia(series.runProduction(folder, nullptr, &qaCli, &imgCli, false, false, true));
        for (const auto &reason : interruptions) qWarning() << reason;
        require(complete && interruptions.isEmpty() && ovFlow.generatedCount == submissions + 5
                && series.state().shots.last().state == "APPROVED",
                "Generate through the third part without a manual continuation");
        const auto path = awaitMedia(series.assembleVideoScope(folder, QDir(folder).filePath("story_full_preview.mp4"),
            StoryProductionWorkflow::AssemblyScope::FullCombined));
        require(QFileInfo(path).size() > 0 && series.state().assembledVideoPath == path,
                "Assemble one combined local preview from the three parts");
        require(awaitMedia(series.runProduction(folder, nullptr, &qaCli, &imgCli, false, false, true))
                && ovFlow.generatedCount == submissions + 5,
                "A resumed run must not regenerate completed parts");
    }

    // Exercise the real feedback queue, director, keyframes, motion review and assembly
    // with local stand-ins for the paid providers.
    {
        WidgetStoryStudio studio({}, nullptr, nullptr);
        auto frames = strict;
        const auto makeFrame = [&](const QString &name, const QColor &color) {
            const auto path = workDir.filePath(name);
            QImage image(90, 160, QImage::Format_RGB32);
            image.fill(color);
            require(image.save(path), "Save a distinct continuity reference");
            return path;
        };
        frames.shots[0].startFramePath = makeFrame("first.png", Qt::red);
        frames.shots[0].lastFrameImagePath = makeFrame("previous.png", Qt::green);
        frames.shots[1].startFramePath = makeFrame("current.png", Qt::blue);
        frames.shots[2].startFramePath = workDir.filePath("missing.png");
        studio.loadState(frames);
        auto *strip = studio.findChild<QListWidget *>("listStoryShotFilmstrip");
        auto *start = studio.findChild<QPushButton *>("storyCurrentStartFrame");
        auto *end = studio.findChild<QPushButton *>("storyPreviousEndFrame");
        const auto color = [](QPushButton *button) {
            const auto image = button->icon().pixmap(45, 80).toImage();
            return image.pixelColor(image.rect().center());
        };
        require(strip && start && end && end->isHidden() && color(start) == Qt::red,
                "The first clip shows its opening frame only");
        strip->setCurrentRow(1);
        require(!end->isHidden() && color(end) == Qt::green && color(start) == Qt::blue
                && start->accessibleName().contains("S02") && end->accessibleName().contains("S01"),
                "Selecting a clip pairs the previous ending with its own start keyframe");
        start->click();
        auto *zoom = start->findChild<QDialog *>();
        require(zoom && zoom->isVisible() && studio.currentState().shots[1].humanFeedbackAction.isEmpty(),
                "Enlarging a frame does not queue a fix");
        zoom->close();
        strip->setCurrentRow(2);
        require(start->icon().isNull() && !start->isEnabled() && !start->text().isEmpty(),
                "A missing start frame cannot display a stale image");
        studio.loadState(StoryProductionState{});
        require(end->isHidden() && start->icon().isNull(), "An empty project clears both references");
        auto *all = studio.findChild<QCheckBox *>("checkStoryRunAllParts");
        auto *run = studio.findChild<QPushButton *>("buttonStoryRunContinuous");
        auto *fresh = studio.findChild<QPushButton *>("buttonStoryReplan");
        auto *delivery = studio.findChild<QComboBox *>("comboStoryDeliveryParts");
        require(all && run && fresh && delivery, "Continuous delivery controls");
        delivery->setCurrentIndex(delivery->findData(3));
        require(!all->isHidden() && !all->isChecked() && run->text().contains("Part 1"),
                "Generating every part requires an explicit choice");
        all->setChecked(true);
        require(run->text().contains("Generate All Parts") && fresh->text().contains("Start Fresh (All Parts)"),
                "Make the scope of resume and fresh generation explicit");
        delivery->setCurrentIndex(delivery->findData(1));
        require(all->isHidden() && !all->isChecked(), "Single delivery clears the multi-part opt-in");
    }
    const auto feedbackDir = workDir.filePath("clip_feedback");
    const auto feedbackManifest = QDir(feedbackDir).filePath("story_production.json");
    ready.teaserStopAfterShotIndex = 2;
    ready.enableSubtitles = true;
    ready.humanConfirmedFinalVideo = true;
    require(ready.saveToFile(feedbackManifest), "Save a completed part for replacement");
    {
        WidgetStoryStudio studio({}, nullptr, nullptr);
        studio.setProjectDir(feedbackDir);
        auto *choice = studio.findChild<QComboBox *>("comboStoryClipReplacement");
        auto *table = studio.findChild<QTableWidget *>("tableStoryProduction");
        auto *strip = studio.findChild<QListWidget *>("listStoryShotFilmstrip");
        auto *apply = studio.findChild<QPushButton *>("buttonStoryApplyAllFeedback");
        require(choice && table && strip && strip->count() == 3 && apply && choice->count() == 4 && choice->currentData().toInt() == 1,
                "Old manifests start with a single-clip fix");
        table->selectRow(0);
        choice->setCurrentIndex(choice->findData(2));
        require(apply->isEnabled() && apply->text().contains("2 new clips"), "Show the queued number of clips before spending credits");
        table->selectRow(1);
        require(choice->currentData().toInt() == 1, "The count belongs to one clip only");
        auto *cancel = studio.findChild<QPushButton *>("buttonStoryClipClearFeedback");
        require(cancel && cancel->text() == "Cancel fix" && !cancel->toolTip().isEmpty()
                && cancel->maximumWidth() >= cancel->sizeHint().width(), "Show the complete Cancel fix label and tooltip");
        choice->setCurrentIndex(choice->findData(2));
        require(studio.currentState().shots[1].humanFeedbackAction == "regenerate", "Queue a second fix");
        const QColor queuedColor("#ffbb75");
        require(strip->item(0)->foreground().color() == queuedColor && strip->item(1)->foreground().color() == queuedColor
                && !strip->item(2)->data(Qt::ForegroundRole).isValid(), "Only queued fixes have light orange filmstrip text");
        cancel->click();
        require(strip->item(0)->foreground().color() == queuedColor && !strip->item(1)->data(Qt::ForegroundRole).isValid(),
                "Cancel restores the default text color for just that clip");
        require(studio.currentState().shots[1].humanFeedbackAction.isEmpty()
                && studio.currentState().shots[1].effectiveClipPath() == ready.shots[1].effectiveClipPath()
                && studio.currentState().shots[0].humanFeedbackAction == "regenerate",
                "Cancel only the selected fix and keep the current video");
        table->selectRow(0);
        require(choice->currentData().toInt() == 2, "Restore the selected count on return");
    }
    StoryProductionState queued;
    require(StoryProductionState::loadFromFile(feedbackManifest, &queued)
            && queued.shots[0].humanReplacementCount == 2 && queued.shots[0].humanFeedbackAction == "regenerate",
            "Queued split survives a restart");
    require(ShotContract::fromJson(QJsonObject{{"humanFeedbackAction", "regenerate"}}).humanReplacementCount == 1,
            "Older queued fixes do not expand");
    StoryProductionWorkflow fixes;
    fixes.setManifestPath(feedbackManifest);
    fixes.setState(queued);
    const int beforeSplit = ovFlow.generatedCount;
    require(!fixes.setClipHumanFeedback(0, "regenerate", {}, 0, false, false, 4), "Reject excessive replacement counts");
    writeFile(qaScript, QByteArray(R"PY(
import sys,json
text=sys.stdin.read()
if 'REPLACEMENT CUT REVIEW' in text:
    print(json.dumps(dict(ok=True,evidence='Both angles verified in order.',fixes=[])))
elif 'Direct a clip replacement' in text:
    data=json.loads(text.split("Context JSON follows.\n")[1].splitlines()[0])
    count=3 if data['request']=='Show her decision' else 2
    talk=bool(data['replace']['line'])
    shots=[dict(sceneSummary='Angle '+str(i),startFramePrompt='Julia in the plaza.',
           videoPrompt='Her gaze steadies.' if i else 'She looks up.',editSec=3,
           direction=dict(atStart=['heroine'],enter=[],emotions={'heroine':'calm -> alert'},
           cause='She sees him.',emotion='ordinary')) for i in range(count)]
    print(json.dumps(dict(lineClip=1 if talk else 0,shots=shots)))
elif 'Inspect generated keyframe' in text:
    print(json.dumps(dict(ok=True)))
else:
    print(json.dumps(dict(status='APPROVED',productAccuracy=95,characterConsistency=95,
        motionQuality=95,narrativeExecution=95,correctionVerified=True,correctionEvidence='Action visible',eventSec=1.0,defects=[],repairAction='APPROVE')))
)PY"));
    require(fixes.setClipHumanFeedback(2, "regenerate", "Show her decision", 0, false, false, 0),
            "Let the director choose how many clips for another original shot");
    auto result = awaitMedia(fixes.applyAllClipFeedback(feedbackDir, nullptr, &qaCli, &imgCli));
    for (const auto &error : result.errors) qWarning() << error;
    const auto &cut = fixes.state();
    require(result.ok && result.regeneratedCount == 2 && ovFlow.generatedCount == beforeSplit + 5
            && cut.shots.size() == 6 && cut.teaserStopAfterShotIndex == 5,
            "Two clips and three AI-selected angles replace the intended originals in one batch");
    {
        WidgetStoryStudio studio({}, nullptr, nullptr);
        studio.loadState(cut);
        auto *strip = studio.findChild<QListWidget *>("listStoryShotFilmstrip");
        require(strip && strip->count() == cut.shots.size(), "Show all approved replacement clips");
        for (int i = 0; i < strip->count(); ++i)
            require(!strip->item(i)->data(Qt::ForegroundRole).isValid(), "Applied fixes clear the orange highlight");
    }
    require(cut.shots[0].spokenDialogue == ready.shots[0].spokenDialogue
            && cut.shots[0].subtitleText == ready.shots[0].subtitleText && cut.shots[0].speakerId == "heroine"
            && cut.shots[0].startFramePath == ready.shots[0].startFramePath
            && cut.shots[1].spokenDialogue.isEmpty() && cut.shots[1].subtitleText.isEmpty()
            && cut.shots[1].startFramePath != cut.shots[0].startFramePath
            && cut.shots[2].toJson() == queued.shots[1].toJson() && cut.shots[5].splitOrigin == "S03"
            && !cut.humanConfirmedFinalVideo && !cut.assemblyRecords.contains(key)
            && Development::deliveryIssues(cut, 1).isEmpty(),
            "Keep dialogue exactly once, preserve the middle clip, invalidate stale approval and respect the screenplay");
    auto atLimit = cut;
    atLimit.storyArc.insert("minimumDurationSec", 300);
    for (int n = 0; n < 27; ++n)
        atLimit.shots.append(mkShot(QString("extra%1").arg(n), 1, "B3", {"heroine"}));
    require(Development::validatePart(atLimit, 1).isEmpty(), "Manual splits fit a 30-shot part");
    atLimit.shots.append(mkShot("over", 1, "B3", {"heroine"}));
    require(!Development::validatePart(atLimit, 1).isEmpty(), "Only the user-selected angles are exempt from the planning cap");
    require(!awaitMedia(fixes.assembleVideoScope(feedbackDir, workDir.filePath("replaced.mp4"),
            StoryProductionWorkflow::AssemblyScope::Part1Only)).isEmpty()
            && cut.assemblyRecords.value(key).toObject().value("timeline").toArray().size() == 6,
            "Assemble all six shots in the new part");
    require(fixes.setClipHumanFeedback(0, "regenerate", "wrong count", 0, false, false, 3),
            "Queue an explicit three-clip change");
    result = awaitMedia(fixes.applyAllClipFeedback(feedbackDir, nullptr, &qaCli, &imgCli));
    require(!result.ok && ovFlow.generatedCount == beforeSplit + 5 && cut.shots.size() == 6,
            "Refuse a wrong count before any video submission");
    auto reject = readFile(qaScript);
    reject.replace("status='APPROVED'", "status='REJECTED' if 'S01B' in __import__('os').getcwd() else 'APPROVED'");
    writeFile(qaScript, reject);
    queued.shots[0].maxAttempts = 1;
    fixes.setState(queued);
    const int paid = queued.totalGenerationAttempts;
    result = awaitMedia(fixes.applyAllClipFeedback(feedbackDir, nullptr, &qaCli, &imgCli));
    StoryProductionState rescued;
    require(!result.ok && result.failedCount == 1 && ovFlow.generatedCount == beforeSplit + 7
            && StoryProductionState::loadFromFile(feedbackManifest, &rescued)
            && rescued.shots.size() == 3 && rescued.shots[0].toJson() == queued.shots[0].toJson()
            && QFileInfo::exists(rescued.shots[0].effectiveClipPath()) && rescued.totalGenerationAttempts == paid + 2,
            "A rejected second clip leaves the original and request intact while counting both paid attempts");
    // A user inserts a speaking or silent cutaway before the original reply.
    // The old director often copied timing=under without copying cueSec.
    auto requests = queued;
    requests.shots[0].direction.insert("timing", "under");
    requests.shots[0].direction.insert("cueSec", 1.0);
    requests.shots[0].humanNote = "Show his mother talking first";
    requests.shots[0].maxAttempts = 1;
    fixes.setState(requests);
    writeFile(qaScript, QByteArray(R"PY(
import sys,json
text=sys.stdin.read()
if 'REPLACEMENT CUT REVIEW' in text:
    print(json.dumps(dict(ok=True,evidence='Both angles verified in order.',fixes=[])))
elif 'Direct a clip replacement' in text:
    data=json.loads(text.split("Context JSON follows.\n")[1].splitlines()[0])
    speaking='talking' in data['request']
    def angle(actor, motion):
        return dict(sceneSummary=motion,startFramePrompt='Static medium angle.',videoPrompt=motion,editSec=4,
            direction=dict(atStart=[actor],enter=[],emotions={actor:'calm -> alert'},
                cause='She sees him.',emotion='ordinary',timing='under'))
    plan=dict(lineClip=2,shots=[angle('leo_mother','She stands by the passenger door of the parked sedan.'),
                                angle('heroine','Julia lifts her brows.')])
    if speaking:
        plan['openingLine']=dict(speakerId='leo_mother',text='Look at him.',requestQuote='his mother talking first')
    print(json.dumps(plan))
elif 'Inspect generated keyframe' in text:
    print(json.dumps(dict(ok=True)))
else:
    print(json.dumps(dict(status='APPROVED',productAccuracy=95,characterConsistency=95,
        motionQuality=95,narrativeExecution=95,correctionVerified=True,correctionEvidence='Action visible',eventSec=1.0,defects=[],repairAction='APPROVE')))
)PY"));
    for (bool speaking : {true, false})
    {
        fixes.setState(requests);
        if (!speaking) fixes.setClipHumanFeedback(0, "regenerate", "Show her beside the car first", 0, false, false, 2);
        result = awaitMedia(fixes.applyAllClipFeedback(feedbackDir, nullptr, &qaCli, &imgCli));
        for (const auto &error : result.errors) qWarning() << error;
        require(result.ok && cut.shots.size() == 4 && cut.shots[0].characterIds == QStringList{"leo_mother"}
                && cut.shots[0].startFramePath != requests.shots[0].startFramePath
                && cut.shots[0].direction.value("timing") == "after"
                && cut.shots[0].spokenDialogue == (speaking ? "Look at him." : "")
                && cut.shots[1].direction.value("cueSec").toDouble() == 1.
                && cut.shots[1].startFramePath == requests.shots[0].startFramePath
                && cut.shots[1].spokenDialogue == requests.shots[0].spokenDialogue
                && Development::validatePart(StoryProductionState::fromJson(cut.toJson()), 1).isEmpty(),
                "Handle the new speaker or car angle before the existing reply without lost or impossible cues");
        auto missing = cut;
        missing.shots[1].spokenDialogue.clear();
        require(!Development::validatePart(missing, 1).isEmpty(), "An opening line cannot replace the original dialogue");
    }
    // A provider-incompatible image must not remove the requested opening line.
    auto recoveryScript = readFile(qaScript);
    recoveryScript.replace("elif 'Inspect generated keyframe' in text:", R"PY(
elif 'DIRECTOR REFERENCE RECOVERY' in text:
    print(json.dumps(dict(actorId='heroine',expression='upset -> listening',
        sceneSummary='Julia hears the question.',startFramePrompt='Julia alone by a still wall.',
        videoPrompt='She turns toward the voice.',action='Turns.',change='She listens.')))
elif 'Inspect generated keyframe' in text:)PY");
    recoveryScript.replace("elif 'Inspect generated keyframe' in text:", R"PY(
elif 'HUMAN FRAME CORRECTION' in text:
    print(json.dumps(dict(startFramePrompt='The same woman seen from the other side.',
        videoPrompt='She turns her head slowly.',propStart='At her side.',propEnd='Unchanged.')))
elif 'Inspect generated keyframe' in text:)PY");
    writeFile(qaScript, recoveryScript);
    fixes.setState(requests);
    ovFlow.failAt = ovFlow.generatedCount;
    ovFlow.transportError = "attachment";
    result = awaitMedia(fixes.applyAllClipFeedback(feedbackDir, nullptr, &qaCli, &imgCli));
    require(result.ok && cut.shots[0].startFramePath.endsWith("_v1_start.png")
            && cut.shots[0].characterIds == QStringList{"leo_mother"}
            && cut.shots[0].speakerMode == "on_camera"
            && cut.totalGenerationAttempts == requests.totalGenerationAttempts + 2,
            "A technical timeout gets one reviewed same-cast variation before changing the scene");

    // Exercise the real local mux with a deterministic voice fixture, no model download.
    const auto voiceDir = workDir.filePath("test_voice");
    QDir().mkpath(voiceDir + "/env/bin");
    const auto voice = voiceDir + "/env/bin/python";
    writeFile(voice, QByteArray(R"PY(#!/usr/bin/env python3
import json,sys,wave,os
assert json.load(sys.stdin)['line']=='Look at him.'
with wave.open('voice.wav','wb') as f:
    f.setparams((1,2,16000,0,'NONE',''))
    f.writeframes(bytes(32000))
print(json.dumps(dict(path=os.path.abspath('voice.wav'))))
)PY"));
    QFile::setPermissions(voice, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
    const auto previousVoice = qgetenv("QS_STORY_VOICE_DIR");
    qputenv("QS_STORY_VOICE_DIR", voiceDir.toUtf8());
    auto voiced = requests;
    voiced.enableSpokenDialogue = true;
    fixes.setState(voiced);
    ovFlow.prompts.clear();
    ovFlow.audioFailures = 2;
    const auto beforeAudio = ovFlow.generatedCount;
    result = awaitMedia(fixes.applyAllClipFeedback(feedbackDir, nullptr, &qaCli, &imgCli));
    require(!result.ok && ovFlow.generatedCount == beforeAudio + 1 && ovFlow.prompts.size() == 3
            && ovFlow.prompts[1].contains("One clear voice") && ovFlow.prompts[1].contains("Look at him.")
            && ovFlow.prompts[2].contains("Silent reaction") && !ovFlow.prompts[2].contains("Look at him.")
            && cut.shots[0].toJson() == voiced.shots[0].toJson(),
            "Native audio, simplified speech, silent listener then save mix until actual audio is checked");
    auto heard = recoveryScript;
    heard.replace("repairAction='APPROVE'", "repairAction='APPROVE',performance=dict(audioChecked=True),"
                  "subtitleCues=[dict(startSec=0.1,endSec=1.0,text='Look at him.')]");
    writeFile(qaScript, heard);
    result = awaitMedia(fixes.applyAllClipFeedback(feedbackDir, nullptr, &qaCli, nullptr));
    for (const auto &error : result.errors) qWarning() << error;
    require(result.ok && ovFlow.generatedCount == beforeAudio + 2 && cut.shots[0].videoPath.endsWith(".dialogue.mp4")
            && cut.shots[0].speakerMode == "off_camera" && cut.shots[0].spokenDialogue == "Look at him."
            && cut.totalGenerationAttempts == voiced.totalGenerationAttempts + 4,
            "Resume saved dialogue QA, keep the line and generate only the reply");
    if (previousVoice.isNull()) qunsetenv("QS_STORY_VOICE_DIR");
    else qputenv("QS_STORY_VOICE_DIR", previousVoice);
    writeFile(qaScript, recoveryScript);
    fixes.setState(requests);
    ovFlow.failAt = ovFlow.generatedCount;
    ovFlow.transportError = "unsupported_reference";
    result = awaitMedia(fixes.applyAllClipFeedback(feedbackDir, nullptr, &qaCli, &imgCli));
    for (const auto &error : result.errors) qWarning() << error;
    require(result.ok && cut.shots[0].speakerMode == "off_camera"
            && cut.shots[0].spokenDialogue == "Look at him." && cut.shots[0].speakerId == "leo_mother"
            && cut.shots[0].characterIds == QStringList{"heroine"}
            && cut.shots[1].spokenDialogue == requests.shots[0].spokenDialogue
            && cut.totalGenerationAttempts == requests.totalGenerationAttempts + 2
            && Development::validatePart(cut, 1).isEmpty(),
            "Use a reviewed listener angle after incompatible input without losing lines or charging for upload");

    // A one-clip note can require an entrance before an already approved off-camera line.
    // The failed frame-only draft must not prevent a new plan or change either approved clip.
    {
        StoryProductionWorkflow entrance;
        auto arrival = cut;
        arrival.enableSpokenDialogue = true;
        const auto speakerClip = arrival.shots[0].effectiveClipPath();
        const auto reply = arrival.shots[1].toJson();
        const auto folder = workDir.filePath("entrance");
        const auto manifest = QDir(folder).filePath("story_production.json");
        QDir().mkpath(folder);
        entrance.setState(arrival);
        entrance.setManifestPath(manifest);
        entrance.setClipHumanFeedback(0, "regenerate", "We should see his mother arriving needing help before she talks", 0, true);
        const auto queuedArrival = entrance.state().shots[0].toJson();
        const auto first = ovFlow.generatedCount;
        const auto script = QByteArray(R"PY(
import sys,json
text=sys.stdin.read()
if 'CORRECTION DIRECTOR' in text:
    # Mimic a planner that initially forgets to put the requested arrival in the cast.
    actor='leo_mother'
    arrivals=[actor] if 'Correct the plan' in text else []
    print(json.dumps(dict(kind='insert_before',arrivalId=actor,lineClip=0,shots=[
        dict(sceneSummary='His mother approaches.',startFramePrompt='Julia alone with space to her right.',
             videoPrompt='His distressed mother approaches from the right and stops.',editSec=4,
             direction=dict(atStart=['heroine'],enter=arrivals,emotions={'heroine':'sad -> sad',actor:'worried -> hesitant'},
                            cause='She needs help.',action='She approaches.',emotion='ordinary',timing='after'))])))
elif 'Inspect generated keyframe' in text:
    assert 'correctionVerified' not in text and 'OFF SCREEN' in text
    print(json.dumps(dict(ok=True)))
elif 'MOTION REPAIR EDITOR' in text:
    print(json.dumps(dict(videoPrompt='The mother approaches and stops with her lips closed.')))
elif 'SILENT LEAD-IN' in text:
    assert 'following.mp4' in text and 'arriving needing help' in text
    print(json.dumps(dict(status='APPROVED',productAccuracy=95,characterConsistency=95,
        motionQuality=95,narrativeExecution=95,defects=[],repairAction='APPROVE',
        correctionVerified=True,correctionEvidence='Mother approaches after the opening frame.',
        eventSec=2.2,silent=True)))
)PY");
        auto earlySpeech = script;
        earlySpeech.replace("silent=True", "silent=False");
        writeFile(qaScript, earlySpeech);
        auto applied = awaitMedia(entrance.applyAllClipFeedback(folder, nullptr, &qaCli, &imgCli));
        require(!applied.ok && ovFlow.generatedCount == first + 1
                && entrance.state().shots[0].toJson() == queuedArrival,
                "Spoken audio in the lead-in rejects the insert without touching the old edit");
        writeFile(qaScript, script);
        applied = awaitMedia(entrance.applyAllClipFeedback(folder, nullptr, &qaCli, nullptr));
        for (const auto &error : applied.errors) qWarning() << error;
        const auto &updated = entrance.state();
        require(applied.ok && ovFlow.generatedCount == first + 2 && updated.shots.size() == arrival.shots.size() + 1
                && updated.shots[0].spokenDialogue.isEmpty() && updated.shots[0].subtitleText.isEmpty()
                && updated.shots[0].direction.value("enter").toArray() == QJsonArray{"leo_mother"}
                && !updated.shots[0].direction.contains("feedbackOpening")
                && updated.shots[1].effectiveClipPath() == speakerClip && updated.shots[1].humanFeedbackAction.isEmpty()
                && updated.shots[1].speakerMode == "off_camera" && updated.shots[1].spokenDialogue == "Look at him."
                && updated.shots[2].toJson() == reply && Development::validatePart(updated, 1).isEmpty()
                && updated.teaserStopAfterShotIndex == arrival.teaserStopAfterShotIndex + 1,
                "Resume the new silent entrance only, then keep the existing request and reply exactly once");
        writeFile(qaScript, recoveryScript);
    }

    fixes.setState(requests);
    const auto beforeInterruption = ovFlow.generatedCount;
    ovFlow.failAt = beforeInterruption + 1;
    ovFlow.transportError = "interrupted";
    result = awaitMedia(fixes.applyAllClipFeedback(feedbackDir, nullptr, &qaCli, &imgCli));
    require(!result.ok && cut.shots[0].toJson() == requests.shots[0].toJson()
            && ovFlow.generatedCount == beforeInterruption + 1, "An interruption cannot replace part of the edit");
    StoryProductionWorkflow resumed;
    StoryProductionState reloaded;
    require(StoryProductionState::loadFromFile(feedbackManifest, &reloaded), "Restart from pending feedback");
    resumed.setState(reloaded);
    resumed.setManifestPath(feedbackManifest);
    // No director or image generator is available to repeat the previous setup.
    writeFile(qaScript, "import json,sys\nprint(json.dumps(dict(ok=True,evidence='Complete sequence',fixes=[]) "
                        "if 'REPLACEMENT CUT REVIEW' in sys.stdin.read() else dict(status='APPROVED',productAccuracy=95,characterConsistency=95,"
                        "motionQuality=95,narrativeExecution=95,correctionVerified=True,correctionEvidence='Action visible',eventSec=1.0,defects=[],repairAction='APPROVE')))\n");
    result = awaitMedia(resumed.applyAllClipFeedback(feedbackDir, nullptr, &qaCli, nullptr));
    for (const auto &error : result.errors) qWarning() << error;
    require(result.ok && ovFlow.generatedCount == beforeInterruption + 2
            && resumed.state().shots[0].spokenDialogue == "Look at him.",
            "Reuse the saved plan, images and approved first angle after restart");
    require(!Direction::visualRisk("A passenger stands by the car").isEmpty()
            && !Direction::visualRisk("A passenger car arrives").isEmpty()
            && !Direction::visualRisk("He lifts her off the bench").isEmpty(),
            "Keep rejecting background people, moving cars and lifts");
    fixes.setState(requests);
    fixes.setClipHumanFeedback(0, "regenerate", "Repair the sleeve.");
    const auto oldShot = cut.shots[0].toJson();
    writeFile(qaScript, "import json,sys\nprint(json.dumps(dict(kind='frame') if 'CORRECTION DIRECTOR' in sys.stdin.read() else dict(status='REJECTED',productAccuracy=90,characterConsistency=80,"
                        "motionQuality=35,narrativeExecution=50,correctionVerified=False,correctionEvidence='Wrong arm',defects=[],repairAction='ESCALATE',summary='Early reaction')))\n");
    result = awaitMedia(fixes.applyAllClipFeedback(feedbackDir, nullptr, &qaCli, &imgCli));
    require(!result.ok && cut.shots[0].toJson() == oldShot && cut.totalGenerationAttempts == requests.totalGenerationAttempts + 1,
            "A failed one-clip fix must preserve the prior approved take, trim and queued feedback");
    fixes.setState(requests);
    fixes.setClipHumanFeedback(0, "regenerate", "Fix the elbow", 0, true);
    auto correctionScript = QByteArray(R"PY(
import sys,json
text=sys.stdin.read()
if 'CORRECTION DIRECTOR' in text:
    print(json.dumps(dict(kind='frame')))
elif 'HUMAN FRAME CORRECTION' in text:
    pose='resting at waist height' if 'elbow still twisted' in text else 'beside her'
    print(json.dumps(dict(startFramePrompt='Both elbows '+pose,videoPrompt='Her wrist relaxes '+pose,
        propStart='Hands '+pose,propEnd='Fingers relax.')))
elif 'Inspect generated keyframe' in text:
    fixed='at waist height' in text
    print(json.dumps(dict(ok=True,severity='minor',correctionVerified=fixed,
           correctionEvidence='natural bend' if fixed else 'elbow still twisted')))
else:
    print(json.dumps(dict(status='APPROVED',productAccuracy=95,characterConsistency=95,correctionVerified=True,
        correctionEvidence='Both elbows stay visible',motionQuality=95,narrativeExecution=95,
        defects=[],repairAction='APPROVE')))
)PY");
    auto missingEvidence = correctionScript;
    missingEvidence.replace("correctionVerified=fixed", "ignored=fixed");
    writeFile(qaScript, missingEvidence);
    const auto beforeCorrection = ovFlow.generatedCount;
    result = awaitMedia(fixes.applyAllClipFeedback(feedbackDir, nullptr, &qaCli, &imgCli));
    require(!result.ok && ovFlow.generatedCount == beforeCorrection && cut.shots[0].humanRebuildStartFrame,
            "An overall pass without an explicit correction check must not buy motion");
    writeFile(qaScript, correctionScript);
    result = awaitMedia(fixes.applyAllClipFeedback(feedbackDir, nullptr, &qaCli, &imgCli));
    for (const auto &error : result.errors) qWarning() << error;
    require(result.ok && ovFlow.generatedCount == beforeCorrection + 1
            && cut.shots[0].videoPrompt.contains("waist height")
            && cut.shots[0].startFramePrompt.contains("waist height")
            && cut.shots[0].spokenDialogue == requests.shots[0].spokenDialogue,
            "A specific unresolved defect overrides a generic pass and rewrites both prompts before spending");
    // The request specifies the dramatic result, not the words. Exercise the
    // real planner, screenplay checks, voice prompts and subtitle assembly.
    {
        const auto folder = workDir.filePath("expanded_scene");
        QDir().mkpath(folder);
        StoryProductionWorkflow edit;
        auto initial = ready;
        initial.enableSpokenDialogue = true;
        initial.enableSubtitles = true;
        initial.shots[0].maxAttempts = 1;
        edit.setState(initial);
        const auto manifest = QDir(folder).filePath("story_production.json");
        edit.setManifestPath(manifest);
        const auto note = QStringLiteral("First they enter the restaurant. Only in clip two does she notice "
                                         "the woman alone. Third clip should be an extra humilation.");
        const auto script = QByteArray(R"PY(
import sys,json
text=sys.stdin.read()
if 'DIALOGUE TIMING CHECK' in text:
    heard='Do I know you?' in text
    print(json.dumps(dict(audioChecked=heard,subtitleCues=[dict(startSec=.1,endSec=2.,text='Do I know you?')] if heard else [])))
elif 'REPLACEMENT CUT REVIEW' in text:
    import os
    data=json.loads(text.split("Context JSON follows.\n")[1])
    rows=data['angles']
    assert all(os.path.isfile(a['file']) for a in rows)
    assert rows[2]['line']=='Did he leave you with the bill again?'
    fixes=[dict(shotId=rows[2]['id'],problem='Missing off-camera breath')]
    if rows[0]['scene']!='Visible entrance':
        fixes.extend(dict(shotId=a['id'],problem='Show the entry or discovery here') for a in rows[:2])
    elif rows[1]['scene']=='Recognition':
        fixes.append(dict(shotId=rows[1]['id'],problem='Table jumps in height'))
    print(json.dumps(dict(ok=False,evidence='Entrance and discovery checked.',fixes=fixes)))
elif 'EDITORIAL ARBITRATION' in text:
    data=json.loads(text.split("Context JSON follows.\n")[1])
    print(json.dumps(dict(decisions=[dict(index=i,blocking='breath' not in f['problem'],
        reason='Unrequested flourish' if 'breath' in f['problem'] else 'Visible continuity or action error')
        for i,f in enumerate(data['fixes'])])))
elif 'REPAIR FLAGGED ANGLES' in text:
    data=json.loads(text.split("Context JSON follows.\n")[1].splitlines()[0])
    rows=data['angles']
    second=rows[0]['scene']=='Visible entrance'
    assert [a['id'] for a in rows[1 if second else 0:2]]==[f['shotId'] for f in data['fixes']]
    def revise(a,scene):
        d=a['direction']
        if scene=='Visible entrance':
            d.update(atStart=[],enter=['leo_mother'])
        return dict(shotId=a['id'],sceneSummary=scene,startFramePrompt='Empty doorway.' if d['enter'] else 'Julia seated alone.',
                    videoPrompt='She walks in.' if d['enter'] else 'She looks up.',direction=d)
    if second:
        matched=revise(rows[1],'Matched table')
        matched['startFramePrompt']='Julia sits at the same waist-high table.'
        print(json.dumps(dict(shots=[matched])))
    else:
        print(json.dumps(dict(shots=[revise(rows[0],'Visible entrance'),revise(rows[1],'Recognition')])))
elif 'DIALOGUE EDIT REVIEW' in text:
    print(json.dumps(dict(ok='Fix the sleeve' not in text,fix='Keep the words for a visual fix.')))
elif 'Direct a clip replacement' in text or 'CORRECTION DIRECTOR' in text:
    def angle(actor,motion):
        return dict(sceneSummary=motion,startFramePrompt='Static medium angle.',videoPrompt=motion,editSec=3,
            direction=dict(atStart=[actor],enter=[],emotions={actor:'calm -> alert'},cause='She sees her.',emotion='ordinary'))
    if 'Direct a clip replacement' in text:
        quote='Fix the sleeve' if 'Fix the sleeve' in text else 'extra humilation'
        third=angle('leo_mother','She smiles at Julia.')
        third['dialogue']=dict(speakerId='leo_mother',text='Did he leave you with the bill again?')
        third['direction'].update(atStart=['leo_mother','heroine'],emotion='humiliation',listener='heroine',
            trigger='The insult lands.',change='Her smile fades.',timing='after')
        third['direction']['emotions']['heroine']='calm -> hurt'
        print(json.dumps(dict(dialogueIntent='expand',requestQuote=quote,lineClip=2,shots=[
            angle('leo_mother','She steps inside.'),angle('heroine','Julia notices her.'),third])))
    else:
        shot=angle('heroine','Julia looks up.')
        shot['dialogue']=dict(speakerId='heroine',text='Do I know you?')
        print(json.dumps(dict(kind='motion',dialogueIntent='rewrite',requestQuote='Replace her line',
                              lineClip=1,shots=[shot])))
elif 'Inspect generated keyframe' in text:
    print(json.dumps(dict(ok=True)))
else:
    line='Did he leave you with the bill again?' if 'clip 3 of 3' in text else 'Stale caption'
    print(json.dumps(dict(status='APPROVED',productAccuracy=95,characterConsistency=95,
        motionQuality=95,narrativeExecution=95,defects=[],repairAction='APPROVE',
        correctionVerified=True,correctionEvidence='Action visible.',eventSec=1.0,
        subtitleCues=[dict(startSec=.1,endSec=3.,text=line)],
        performance=dict(visible=True,complete=True,triggerSec=3.0,reactionSec=3.1,responseEndSec=4.7,audioChecked=True))))
)PY");
        auto interrupted = script;
        interrupted.replace("Did he leave you with the bill again?' if 'clip 3 of 3'", "Incorrect transcription' if 'clip 3 of 3'");
        writeFile(qaScript, interrupted);
        QStringList feedbackLog;
        QObject::connect(&edit, &StoryProductionWorkflow::progress, &edit, [&](const QString &message) {
            feedbackLog << message;
        });
        const int submissions = ovFlow.generatedCount;
        ovFlow.duration = 6;
        edit.setClipHumanFeedback(0, "regenerate", note, 0, false, false, 3);
        auto applied = awaitMedia(edit.applyAllClipFeedback(folder, nullptr, &qaCli, &imgCli));
        require(!applied.ok && edit.state().storyArc == initial.storyArc && edit.state().shots.size() == 3
                && ovFlow.generatedCount == submissions + 3,
                "Keep the original screenplay and timeline until the last angle passes QA");
        writeFile(qaScript, script);
        applied = awaitMedia(edit.applyAllClipFeedback(folder, nullptr, &qaCli, &imgCli));
        for (const auto &error : applied.errors) qWarning() << error;
        const auto &expanded = edit.state();
        require(feedbackLog.join(' ').contains("Table jumps in height")
                && feedbackLog.join(' ').contains("Unrequested flourish"),
                "Show each review objection and why editorial arbitration kept or dismissed it");
        const QString insult = "Did he leave you with the bill again?";
        require(applied.ok && expanded.shots.size() == 5 && expanded.shots[0].spokenDialogue.isEmpty()
                && expanded.shots[1].spokenDialogue == initial.shots[0].spokenDialogue
                && expanded.shots[2].speakerId == "leo_mother" && expanded.shots[2].spokenDialogue == insult
                && expanded.shots[2].subtitleText == insult && expanded.shots[2].targetEditDurationSec >= 5.
                && !Development::timedSubtitles(expanded.shots[2], insult, 6, 0).isEmpty()
                && ovFlow.generatedCount == submissions + 6 && ovFlow.prompts.at(ovFlow.prompts.size() - 4).count(insult) == 1
                && expanded.shots[0].sceneSummary == "Visible entrance" && expanded.shots[1].sceneSummary == "Matched table"
                && !ovFlow.prompts.last().contains(insult)
                && expanded.shots[3].toJson() == initial.shots[1].toJson(),
                "The third clip adds an original insult, timed for speech and a visible response");
        StoryProductionState saved;
        require(StoryProductionState::loadFromFile(manifest, &saved)
                && Development::chapter(saved, 1).value("beats").toArray().first().toObject()
                       .value("editedDialogue").toArray().size() == 2
                && Development::validatePart(saved, 1).isEmpty(), "Persist the expanded screenplay in order");
        WidgetStoryStudio studio({}, nullptr, nullptr);
        studio.loadState(saved);
        auto *readScript = studio.findChild<QPushButton *>("buttonReadCurrentScript");
        require(readScript, "Offer the current script independently of the original prose");
        QString transcript;
        QTimer::singleShot(0, &studio, [&]() {
            if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
            {
                if (auto *view = dialog->findChild<QPlainTextEdit *>()) transcript = view->toPlainText();
                dialog->accept();
            }
        });
        readScript->click();
        require(transcript.contains(insult) && transcript.indexOf(initial.shots[0].spokenDialogue) < transcript.indexOf(insult),
                "Show the added line after the original in the script reader");
        saved.shots[2].spokenDialogue.clear();
        require(!Development::validatePart(saved, 1).isEmpty(), "An added line cannot silently disappear");
        saved = expanded;
        saved.shots[2].subtitleText = "Wrong subtitle";
        require(!Development::validatePart(saved, 1).isEmpty(), "Added lines require matching subtitles");
        edit.setState(initial);
        const int afterRepair = ovFlow.generatedCount;
        edit.setClipHumanFeedback(0, "regenerate", "Fix the sleeve", 0, false, false, 3);
        applied = awaitMedia(edit.applyAllClipFeedback(folder, nullptr, &qaCli, &imgCli));
        require(!applied.ok && ovFlow.generatedCount == afterRepair && edit.state().storyArc == initial.storyArc,
                "A visual-only fix cannot authorize extra words even if the director quotes it");
        edit.setClipHumanFeedback(0, "regenerate", "Replace her line with Do I know you?", 0, false, false, 1);
        applied = awaitMedia(edit.applyAllClipFeedback(folder, nullptr, &qaCli, &imgCli));
        for (const auto &error : applied.errors) qWarning() << error;
        require(applied.ok && ovFlow.generatedCount == afterRepair + 1 && expanded.shots[0].spokenDialogue == "Do I know you?"
                && !Development::timedSubtitles(expanded.shots[0], "Do I know you?", 6, 0).isEmpty()
                && expanded.shots[0].subtitleText == expanded.shots[0].spokenDialogue
                && Development::chapter(expanded, 1).value("beats").toArray().first().toObject().value("line") == "Do I know you?"
                && Development::validatePart(expanded, 1).isEmpty(),
                "An explicit rewrite updates the original screenplay line and caption together");
        ovFlow.duration = 4;
    }
    // A previous approval of a parked substitute is not evidence that the car arrived.
    {
        const auto folder = workDir.filePath("vehicle_feedback");
        QDir().mkpath(folder);
        StoryProductionWorkflow drive;
        auto vehicle = ready;
        vehicle.enableSpokenDialogue = true;
        vehicle.shots[0].maxAttempts = 1;
        vehicle.shots[0].speakerMode = "off_camera";
        drive.setState(vehicle);
        drive.setManifestPath(QDir(folder).filePath("story_production.json"));
        drive.setClipHumanFeedback(0, "regenerate", "First we see the car arrive. Then the man get out of the car.", 0, true, false, 2);
        const auto original = drive.state().shots[0].toJson();
        const int submissions = ovFlow.generatedCount;
        const auto carScript = QByteArray(R"PY(
import sys,json
text=sys.stdin.read()
if 'REPLACEMENT CUT REVIEW' in text:
    print(json.dumps(dict(ok=True,evidence='Both angles verified in order.',fixes=[])))
elif 'Direct a clip replacement' in text:
    assert 'vehicleAction' in text and 'already outside' in text
    def angle(step,cast,motion):
        return dict(sceneSummary=motion,startFramePrompt='Private courtyard.',videoPrompt=motion,editSec=4,
            direction=dict(atStart=cast,enter=[],emotions={a:'worried -> attentive' for a in cast},
                vehicleAction=step,cause='Arriving at the courtyard.',emotion='ordinary'))
    start=angle('arrival',[], 'The car arrives and slows to a stop.')
    if 'Correct the plan' not in text: start=angle('', ['leo_mother'], 'Already parked.')
    print(json.dumps(dict(lineClip=2,shots=[start,angle('exit',['leo_mother'],'The driver steps out, then listens.')])))
elif 'Inspect generated keyframe' in text:
    assert 'Require exactly one car' in text
    print(json.dumps(dict(ok=True)))
else:
    assert 'REPLACEMENT SEQUENCE' in text and 'First we see the car arrive' in text
    second='clip 2 of 2' in text
    if second: assert 'earlier_1.mp4' in text
    print(json.dumps(dict(status='APPROVED',productAccuracy=95,characterConsistency=95,
        motionQuality=95,narrativeExecution=95,defects=[],repairAction='APPROVE',
        correctionVerified=True,correctionEvidence='The driver steps out.' if second else 'The car comes to a stop.',
        eventSec=1.0,performance=dict(audioChecked=True),subtitleCues=[
        dict(startSec=1.5,endSec=3.,text='Who is that woman?')] if second else [])))
)PY");
        auto parked = carScript;
        parked.replace("correctionVerified=True", "correctionVerified=False");
        writeFile(qaScript, parked);
        auto applied = awaitMedia(drive.applyAllClipFeedback(folder, nullptr, &qaCli, &imgCli));
        for (const auto &error : applied.errors) qWarning() << error;
        require(!applied.ok && drive.state().shots[0].toJson() == original
                && ovFlow.generatedCount == submissions + 1,
                "S20: reject a generic pass without the actual arrival, before buying the exit");
        drive.setClipHumanFeedback(0, "regenerate", "First the car arrives. Then the driver steps out.", 0, true, false, 2);
        auto arriving = carScript;
        arriving.replace("First we see the car arrive", "First the car arrives");
        writeFile(qaScript, arriving);
        applied = awaitMedia(drive.applyAllClipFeedback(folder, nullptr, &qaCli, &imgCli));
        for (const auto &error : applied.errors) qWarning() << error;
        const auto &shots = drive.state().shots;
        require(applied.ok && ovFlow.generatedCount == submissions + 3 && shots.size() == vehicle.shots.size()+1
                && shots[0].direction.value("vehicleAction") == "arrival" && shots[0].characterIds.isEmpty()
                && shots[1].direction.value("vehicleAction") == "exit" && shots[1].targetEditDurationSec >= 7.
                && shots[1].spokenDialogue == vehicle.shots[0].spokenDialogue,
                "S20: two explicit actions in order and one original line");
        drive.setState(vehicle);
        drive.setClipHumanFeedback(0, "regenerate", "First we see the car arrive. Then the man get out of the car.", 0, true, false, 2);
        auto difficult = carScript;
        difficult.replace("vehicleAction=step,", "vehicleAction=step,change='The driver looks left in relief.',");
        difficult.replace("assert 'Require exactly one car' in text", "pass");
        difficult.replace("second='clip 2 of 2' in text", "second='clip 3 of 3' in text");
        difficult.replace("correctionVerified=True", "silent=not second,correctionVerified='clip 2 of 2' not in text");
        writeFile(qaScript, difficult);
        applied = awaitMedia(drive.applyAllClipFeedback(folder, nullptr, &qaCli, &imgCli));
        for (const auto &error : applied.errors) qWarning() << error;
        require(applied.ok && ovFlow.generatedCount == submissions + 7 && shots.size() == vehicle.shots.size()+2
                && shots[0].direction.value("vehicleAction") == "arrival"
                && shots[1].direction.value("vehicleAction") == "exit" && shots[1].spokenDialogue.isEmpty()
                && shots[2].speakerId == vehicle.shots[0].speakerId && shots[2].speakerMode == "off_camera"
                && shots[2].spokenDialogue == vehicle.shots[0].spokenDialogue
                && shots[2].direction.value("timing") == "after" && !shots[2].direction.contains("vehicleAction")
                && shots[3].shotId == vehicle.shots[1].shotId,
                "Keep approved arrival and separate failed exit from the off-camera line without relaunching");
    }

    // Test a real FFmpeg audio advance on a saved, final-budget off-camera take.
    {
        auto state = ready;
        auto &lineShot = state.shots[0];
        lineShot.speakerMode = "off_camera";
        lineShot.characterIds = QStringList{"leo_mother"};
        lineShot.direction.insert("atStart", QJsonArray{"leo_mother"});
        lineShot.direction.insert("timing", "after");
        lineShot.state = "UNDER_REVIEW";
        lineShot.attemptsUsed = lineShot.maxAttempts = 1;
        lineShot.videoPath = workDir.filePath("timing.mp4");
        lineShot.trimmedVideoPath.clear();
        lineShot.targetEditDurationSec = 4;
        require(QProcess::execute("ffmpeg", {"-v","error","-y","-f","lavfi","-i","color=s=160x288:r=15:d=6",
                "-f","lavfi","-i","sine=duration=1","-af","adelay=1960:all=1,apad","-t","6",
                "-threads","1",lineShot.videoPath}) == 0, "Create timing fixture");
        StoryProductionWorkflow timing;
        timing.setState(state);
        const int beforeEdit = ovFlow.generatedCount;
        writeFile(qaScript, QByteArray(R"PY(
import sys,json
text=sys.stdin.read()
ok='RE-TIMED AUDIO' in text
print(json.dumps(dict(status='APPROVED' if ok else 'REJECTED',productAccuracy=95,characterConsistency=95,
    motionQuality=95,narrativeExecution=95,defects=[],repairAction='APPROVE' if ok else 'RETRY_SAME',
    performance=dict(audioChecked=True,visible=True,complete=True,triggerSec=2.46 if ok else 2.96,reactionSec=2.58),
    subtitleCues=[dict(startSec=1.46 if ok else 1.96,endSec=2.46 if ok else 2.96,text='Who is that woman?')])))
)PY"));
        require(awaitMedia(timing.produceSingleShot(0, workDir.absolutePath(), nullptr, &qaCli, &imgCli, false))
                && timing.state().shots[0].videoPath.endsWith(".retimed.mp4")
                && ovFlow.generatedCount == beforeEdit && QFileInfo::exists(lineShot.videoPath),
                "Verify retimed voice on an existing take without another generation or overwriting the original");
    }
    std::cout << "Continuous overnight no-pause checks passed (minor fast-accept, cast-locked simplify, QA-down & storyboard resilience).\n";
}

static void checkDynamicCliModelSelection()
{
    const QByteArray sampleCache = R"({
        "models": [
            {
                "slug": "gpt-6.2-sol",
                "display_name": "GPT-6.2-Sol",
                "visibility": "list",
                "priority": 2,
                "default_reasoning_level": "low",
                "supported_reasoning_levels": [{"effort":"medium"},{"effort":"high"},{"effort":"xhigh"}]
            },
            {
                "slug": "gpt-reserve",
                "display_name": "GPT-Reserve",
                "visibility": "hide",
                "priority": 1,
                "supported_reasoning_levels": [{"effort":"medium"},{"effort":"high"}]
            },
            {
                "slug": "gpt-6.3-astra",
                "display_name": "GPT-6.3-Astra",
                "visibility": "list",
                "priority": 1,
                "default_reasoning_level": "medium",
                "supported_reasoning_levels": [{"effort":"low"},{"effort":"medium"},{"effort":"high"},{"effort":"xhigh"},{"effort":"max"}]
            }
        ]
    })";
    const QList<CliCodex::ModelSpec> parsed = CliCodex::parseModelsCacheJson(sampleCache);
    require(parsed.size() == 6, "Codex cache parser filters hidden models and produces Medium/High/XHigh for top-ranked models");
    require(parsed[0].slug == QLatin1String("gpt-6.3-astra") && parsed[0].reasoningEffort == QLatin1String("medium"),
            "Codex cache parser sorts by priority (GPT-6.3-Astra first)");
    require(parsed[1].slug == QLatin1String("gpt-6.3-astra") && parsed[1].reasoningEffort == QLatin1String("high"),
            "Codex cache parser includes High effort for GPT-6.3-Astra");
    require(parsed[2].slug == QLatin1String("gpt-6.3-astra") && parsed[2].reasoningEffort == QLatin1String("xhigh"),
            "Codex cache parser includes XHigh effort for GPT-6.3-Astra");

    CliCodex::setModelsForTesting(parsed);
    AbstractCli *astraHigh = AbstractCli::findByName(QStringLiteral("Codex - GPT-6.3-Astra (High)"), false);
    require(astraHigh != nullptr, "Codex - GPT-6.3-Astra (High) registered dynamically");
    require(astraHigh->getModel() == QLatin1String("GPT-6.3-Astra (High)"), "Codex dynamic model reports display model+effort");
    const QStringList codexArgs = astraHigh->promptArgs();
    require(codexArgs.contains(QStringLiteral("--model")) && codexArgs.contains(QStringLiteral("gpt-6.3-astra")),
            "Codex dynamic CLI passes explicit --model <slug>");
    require(codexArgs.contains(QStringLiteral("-c"))
                && codexArgs.contains(QStringLiteral("model_reasoning_effort=\"high\"")),
            "Codex dynamic CLI passes explicit reasoning effort config override");

    AbstractCli *astraMax = AbstractCli::findByName(QStringLiteral("Codex - GPT-6.3-Astra (Max)"), true);
    require(astraMax != nullptr, "Codex dynamic resolver synthesizes saved model+effort variants on demand");
    require(astraMax->promptArgs().contains(QStringLiteral("model_reasoning_effort=\"max\"")),
            "On-demand Codex variant passes requested reasoning effort");

    AbstractCli *claudeOpusHigh = AbstractCli::findByName(QStringLiteral("Claude - Opus (High)"), false);
    require(claudeOpusHigh != nullptr, "Claude - Opus (High) registered dynamically");
    const QStringList claudeArgs = claudeOpusHigh->promptArgs();
    require(claudeArgs.contains(QStringLiteral("--model")) && claudeArgs.contains(QStringLiteral("opus")),
            "Claude dynamic CLI passes explicit --model opus");
    require(claudeArgs.contains(QStringLiteral("--effort")) && claudeArgs.contains(QStringLiteral("high")),
            "Claude dynamic CLI passes explicit --effort high");

    // Restore real local Codex cache if available so test leaves registry clean
    CliCodex::refreshModelsFromCache();
    std::cout << "Dynamic Codex & Claude model selection checks passed.\n";
}

static void checkMultiProductAndInventedProps(const QDir &root)
{
    const QDir base(root.filePath(QStringLiteral("multi_product_story_checks")));
    base.mkpath(QStringLiteral("."));

    const QString coatImg = base.filePath(QStringLiteral("coat.png"));
    const QString heelsImg = base.filePath(QStringLiteral("heels.png"));
    {
        QImage img1(120, 160, QImage::Format_ARGB32);
        img1.fill(QColor(186, 138, 92));
        require(img1.save(coatImg), "write coat reference image");
        QImage img2(120, 160, QImage::Format_ARGB32);
        img2.fill(QColor(212, 175, 55));
        require(img2.save(heelsImg), "write heels reference image");
    }

    // 1. Multi-product ProductionBible + Offline Fallback Plan + Per-Shot Upgrade Cards + Branding Protection
    Storytelling::FeaturedProduct fpCoat;
    fpCoat.productId = QStringLiteral("manual_coat_1");
    fpCoat.displayName = QStringLiteral("Camel Wool Trench Coat");
    fpCoat.productType = QStringLiteral("Coat");
    fpCoat.brand = QStringLiteral("Pradize");
    fpCoat.priceText = QStringLiteral("149.00 €");
    fpCoat.imagePaths = {coatImg};

    Storytelling::FeaturedProduct fpHeels;
    fpHeels.productId = QStringLiteral("amz_heels_1");
    fpHeels.displayName = QStringLiteral("Savina Gold");
    fpHeels.productType = QStringLiteral("Heels");
    fpHeels.brand = QStringLiteral("Pradize");
    fpHeels.priceText = QStringLiteral("59.99 €");
    fpHeels.imagePaths = {heelsImg};

    Storytelling::StoryProductionState st;
    st.templateId = QStringLiteral("gamer_outfit_upgrade");
    st.bible.featuredProducts = {fpCoat, fpHeels};
    st.bible.allowInventedSupportingItems = true;
    st.bible.syncLegacyPrimaryProductFields();
    st.upgradeOverlay.enabled = true;
    st.upgradeOverlay.visualStyle = QStringLiteral("luxury_gaming");
    st.upgradeOverlay.showPrice = true;
    st.upgradeOverlay.soundEffectId = QStringLiteral("pradize_unlock_01");

    Storytelling::StoryPlanner::buildFallbackPlan(st);
    require(st.shots.size() == 4, "Multi-product fallback generates Hook + Coat beat + Heels beat + Ensemble payoff");
    require(st.shots[1].featuredProductId == fpCoat.productId && st.shots[1].triggerUpgradeOverlay,
            "S02 spotlights Coat with upgrade overlay");
    require(st.shots[2].featuredProductId == fpHeels.productId && st.shots[2].triggerUpgradeOverlay,
            "S03 spotlights Heels with upgrade overlay");
    require(st.bible.inventedSupportingItems.size() == 2,
            "Fallback invents missing handbag + jewelry supporting props when allowed");
    for (const auto &inv : st.bible.inventedSupportingItems)
    {
        require(inv.isInventedProp && inv.brand.isEmpty() && inv.priceText.isEmpty(),
                "Invented supporting props are strictly non-Pradize and have no fake price");
    }

    bool isInvCoat = true, isInvHeels = true, isInvProp = false;
    const auto cardCoat = Storytelling::buildUpgradeOverlayForShot(st, st.shots[1], &isInvCoat);
    const auto cardHeels = Storytelling::buildUpgradeOverlayForShot(st, st.shots[2], &isInvHeels);
    require(!isInvCoat && cardCoat.enabled && cardCoat.productName == QStringLiteral("Camel Wool Trench Coat")
                && cardCoat.priceText == QStringLiteral("149.00 €") && cardCoat.thumbnailPath == coatImg,
            "buildUpgradeOverlayForShot resolves exact Coat card & thumbnail for S02");
    require(!isInvHeels && cardHeels.enabled && cardHeels.productName == QStringLiteral("Savina Gold")
                && cardHeels.priceText == QStringLiteral("59.99 €") && cardHeels.thumbnailPath == heelsImg,
            "buildUpgradeOverlayForShot resolves exact Heels card & thumbnail for S03");

    Storytelling::ShotContract invShot;
    invShot.shotId = QStringLiteral("S99");
    invShot.featuredProductId = st.bible.inventedSupportingItems.first().productId;
    invShot.triggerUpgradeOverlay = true;
    const auto cardInv = Storytelling::buildUpgradeOverlayForShot(st, invShot, &isInvProp);
    require(isInvProp && !cardInv.enabled,
            "buildUpgradeOverlayForShot suppresses Pradize card on invented non-Pradize props");

    // Persistence & Creative DNA round-trip
    const QString manifestPath = base.filePath(QStringLiteral("multi_story.json"));
    require(st.saveToFile(manifestPath), "save multi-product story manifest");
    Storytelling::StoryProductionState reloadedSt;
    require(Storytelling::StoryProductionState::loadFromFile(manifestPath, &reloadedSt), "reload multi-product story manifest");
    require(reloadedSt.bible.featuredProducts.size() == 2
                && reloadedSt.bible.inventedSupportingItems.size() == 2
                && reloadedSt.bible.allowInventedSupportingItems
                && reloadedSt.shots[1].featuredProductId == fpCoat.productId
                && reloadedSt.shots[2].featuredProductId == fpHeels.productId,
            "Multi-product fields, invented props, and per-shot featuredProductId survive disk round-trip");

    const QJsonObject dna = reloadedSt.toCreativeDna(QStringLiteral("MULTI1"), QStringLiteral("acc1"), QStringLiteral("full"));
    require(dna.value(QStringLiteral("featuredProductIds")).toArray().size() == 2
                && dna.value(QStringLiteral("featuredProducts")).toArray().size() == 2
                && dna.value(QStringLiteral("inventedSupportingItems")).toArray().size() == 2
                && dna.value(QStringLiteral("allowInventedSupportingItems")).toBool(false),
            "Creative DNA emits multi-product array and invented supporting props");

    // 2. StoryPlanner AI writer prompt & branding-safety enforcement for invented items
    class MockMultiProductCli final : public AbstractCli
    {
    public:
        QString script;
        QString getName() const override { return QStringLiteral("Mock Multi-Product CLI"); }
        QString getDescription() const override { return QStringLiteral("Multi-product check CLI"); }
        bool canGenSvg() const override { return false; }
        bool canGenImages() const override { return false; }
        bool canGenVideosFromText() const override { return false; }
        bool canGenVideoFromImages() const override { return false; }
        QString getExecutable() const override { return QStandardPaths::findExecutable(QStringLiteral("python3")); }
        QStringList promptArgs() const override { return {script}; }
    };

    const QString mockCliScript = base.filePath(QStringLiteral("mock_multi_cli.py"));
    writeFile(mockCliScript, QStringLiteral(
        "import json, os, re, sys\n"
        "prompt = sys.stdin.read()\n"
        "cwd = os.getcwd()\n"
        "with open(os.path.join(cwd, 'captured_prompts.log'), 'a', encoding='utf-8') as lf:\n"
        "    lf.write('---PROMPT---\\n' + prompt + '\\n')\n"
        "if 'BLIND STORY JURY' in prompt:\n"
        "    jury = {'openingHook':9,'curiosityRetention':9,'emotionalTransformation':9,'originality':8,\n"
        "            'causality':9,'payoff':9,'productDesirability':9,'shareability':8,'productionFeasibility':9,\n"
        "            'partsToRevise':[],'criticalDefects':[],'feedback':'Great multi-product arc!'}\n"
        "    m = re.search(r\"'([^']+\\.json)'\", prompt)\n"
        "    if m:\n"
        "        with open(os.path.join(cwd, m.group(1)), 'w', encoding='utf-8') as f: json.dump(jury, f)\n"
        "    print(json.dumps(jury))\n"
        "    sys.exit(0)\n"
        "plan = {\n"
        "    'title': 'Coat + Heels Story',\n"
        "    'hookText': 'Two upgrades, one unforgettable entrance.',\n"
        "    'postDescription': 'Camel coat + gold heels #pradize',\n"
        "    'productionBible': {\n"
        "        'characterDescription': 'Poised 28yo woman',\n"
        "        'locationDescription': 'Parisian dressing room to stone street',\n"
        "        'beforeOutfitDescription': 'Simple black knit and flats',\n"
        "        'afterOutfitDescription': 'Camel Wool Trench Coat, Savina Gold heels, plus burgundy mini bag & gold earrings',\n"
        "        'lightingStyle': 'Golden hour editorial',\n"
        "        'continuityRules': 'Preserve exact Coat and Heels; keep burgundy bag consistent',\n"
        "        'inventedSupportingItems': [\n"
        "            {'displayName': 'Burgundy Crossbody Bag', 'productType': 'Handbag', 'brand': 'Pradize', 'priceText': '199 €', 'visualDescription': 'Glossy oxblood leather mini bag', 'isInventedProp': True},\n"
        "            {'displayName': 'Gold Sculptural Earrings', 'productType': 'Jewelry', 'visualDescription': 'Brushed gold teardrop studs', 'isInventedProp': True}\n"
        "        ]\n"
        "    },\n"
        "    'shots': [\n"
        "        {'shotId': 'S01', 'narrativeFunction': 'hook', 'featuredProductId': '', 'sceneSummary': 'Mirror hook', 'generationMode': 'frames_to_video', 'generationDurationSec': 4, 'targetEditDurationSec': 3.0, 'startFramePrompt': 'Mirror', 'videoPrompt': 'Checks reflection', 'triggerUpgradeOverlay': False},\n"
        "        {'shotId': 'S02', 'narrativeFunction': 'upgrade_reveal', 'featuredProductId': 'manual_coat_1', 'featuredProductName': 'Camel Wool Trench Coat', 'sceneSummary': 'Drapes Coat', 'generationMode': 'start_end_frames', 'generationDurationSec': 4, 'targetEditDurationSec': 3.0, 'startFramePrompt': 'Before', 'endFramePrompt': 'With coat', 'videoPrompt': 'Puts on coat', 'triggerUpgradeOverlay': True},\n"
        "        {'shotId': 'S03', 'narrativeFunction': 'upgrade_reveal', 'featuredProductId': 'amz_heels_1', 'featuredProductName': 'Savina Gold', 'sceneSummary': 'Steps into Heels', 'generationMode': 'start_end_frames', 'generationDurationSec': 4, 'targetEditDurationSec': 3.0, 'startFramePrompt': 'With coat', 'endFramePrompt': 'With coat and heels', 'videoPrompt': 'Steps into heels', 'triggerUpgradeOverlay': True},\n"
        "        {'shotId': 'S04', 'narrativeFunction': 'payoff', 'featuredProductId': 'Burgundy Crossbody Bag', 'sceneSummary': 'Grabs invented bag and steps out', 'generationMode': 'frames_to_video', 'generationDurationSec': 4, 'targetEditDurationSec': 3.0, 'startFramePrompt': 'Hallway', 'videoPrompt': 'Picks up burgundy bag and walks out', 'triggerUpgradeOverlay': True}\n"
        "    ]\n"
        "}\n"
        "m = re.search(r\"'([^']+\\.json)'\", prompt)\n"
        "if m:\n"
        "    with open(os.path.join(cwd, m.group(1)), 'w', encoding='utf-8') as f: json.dump(plan, f)\n"
        "print(json.dumps(plan))\n").toUtf8());

    {
        MockMultiProductCli cli;
        cli.script = mockCliScript;
        const QString planDir = base.filePath(QStringLiteral("ai_plan_allowed"));
        Storytelling::StoryProductionState aiState;
        aiState.bible.featuredProducts = {fpCoat, fpHeels};
        aiState.bible.allowInventedSupportingItems = true;
        aiState.bible.syncLegacyPrimaryProductFields();
        aiState.upgradeOverlay.enabled = true;
        aiState.upgradeOverlay.visualStyle = QStringLiteral("luxury_gaming");
        aiState.upgradeOverlay.showPrice = true;

        QList<int> progressPcts;
        require(awaitMedia(Storytelling::StoryPlanner::planAndScoreStory(
                    aiState, &cli, planDir, {},
                    [&](int cur, int tot, const QString &) {
                        if (tot > 0) progressPcts << qRound((double(cur) * 100.0) / double(tot));
                    })),
                "StoryPlanner plans multi-product + invented props story");
        require(progressPcts.size() >= 3 && progressPcts.last() == 100,
                "StoryPlanner emits granular progress steps reaching 100%");
        const QString wPrompt = QString::fromUtf8(readFile(QDir(planDir).filePath(QStringLiteral("captured_prompts.log"))));
        require(wPrompt.contains(QStringLiteral("Camel Wool Trench Coat"))
                    && wPrompt.contains(QStringLiteral("Savina Gold"))
                    && wPrompt.contains(QStringLiteral("IMAGINED SUPPORTING ITEMS ALLOWED (NON-PRADIZE)"))
                    && wPrompt.contains(QStringLiteral("TARGET AUDIENCE & PROTAGONIST CASTING"))
                    && wPrompt.contains(QStringLiteral("American-Spanish mix")),
                "Writer prompt lists BOTH featured products, authorizes non-Pradize props, and enforces European/American-Spanish casting");
        require(aiState.bible.inventedSupportingItems.size() == 2,
                "Parsed both invented supporting props (bag + earrings)");
        require(aiState.bible.inventedSupportingItems[0].isInventedProp
                    && aiState.bible.inventedSupportingItems[0].brand.isEmpty()
                    && aiState.bible.inventedSupportingItems[0].priceText.isEmpty(),
                "Planner strips any accidental Pradize brand or fake price from invented props");
        require(aiState.shots.size() == 4
                    && aiState.shots[1].triggerUpgradeOverlay
                    && aiState.shots[2].triggerUpgradeOverlay
                    && !aiState.shots[3].triggerUpgradeOverlay,
                "Planner keeps upgrade cards on Coat & Heels shots and forcibly disables Pradize overlay on invented-prop shot");
    }

    {
        MockMultiProductCli cliOff;
        cliOff.script = mockCliScript;
        const QString planOffDir = base.filePath(QStringLiteral("ai_plan_disabled"));
        Storytelling::StoryProductionState aiOff;
        aiOff.bible.featuredProducts = {fpCoat, fpHeels};
        aiOff.bible.allowInventedSupportingItems = false;
        aiOff.bible.syncLegacyPrimaryProductFields();
        require(awaitMedia(Storytelling::StoryPlanner::planAndScoreStory(aiOff, &cliOff, planOffDir)),
                "StoryPlanner plans with invented props disabled");
        const QString wPromptOff = QString::fromUtf8(readFile(QDir(planOffDir).filePath(QStringLiteral("captured_prompts.log"))));
        require(wPromptOff.contains(QStringLiteral("IMAGINED SUPPORTING ITEMS DISABLED"))
                    && aiOff.bible.inventedSupportingItems.isEmpty(),
                "When allowInventedSupportingItems=false, prompt forbids invented props and none are accepted");
    }

    // 3. Styled Upgrade Card thumbnail regeneration (matching video protagonist + film style) & Multi-product FFmpeg Assembly
    {
        const QDir asmWork(base.filePath(QStringLiteral("multi_asm")));
        asmWork.mkpath(QStringLiteral("."));

        // 3a. Verify generateAssets regenerates per-product styled card thumbnails referencing BOTH
        //     bible_character.png (video person) and each product's SKU reference + film style!
        const QString imgCliScript = asmWork.filePath(QStringLiteral("mock_img_cli.py"));
        writeFile(imgCliScript, QStringLiteral(
            "import os, re, sys\n"
            "prompt = sys.stdin.read()\n"
            "cwd = os.getcwd()\n"
            "with open(os.path.join(cwd, 'img_prompts.log'), 'a', encoding='utf-8') as f:\n"
            "    f.write('===IMG===\\n' + prompt + '\\n')\n"
            "m = re.search(r\"as exactly '([^']+\\.png)'\", prompt)\n"
            "if m:\n"
            "    from PIL import Image\n"
            "    out = os.path.join(cwd, m.group(1))\n"
            "    size = (512, 512) if 'card_thumb_' in m.group(1) else (720, 1280)\n"
            "    Image.new('RGB', size, (62, 44, 78)).save(out)\n"
            "    print(m.group(1))\n").toUtf8());
        class MockCardImgCli final : public AbstractCli
        {
        public:
            QString script;
            QString getName() const override { return QStringLiteral("Mock Card Img CLI"); }
            QString getDescription() const override { return QStringLiteral("Image check CLI"); }
            bool canGenSvg() const override { return false; }
            bool canGenImages() const override { return true; }
            bool canGenVideosFromText() const override { return false; }
            bool canGenVideoFromImages() const override { return false; }
            QString getExecutable() const override { return QStandardPaths::findExecutable(QStringLiteral("python3")); }
            QStringList promptArgs() const override { return {script}; }
        };
        MockCardImgCli cardImgCli;
        cardImgCli.script = imgCliScript;

        Storytelling::StoryProductionState assetSt = st;
        assetSt.shots.clear(); // Isolate Bible + styled Upgrade Card icon generation
        Storytelling::StoryProductionWorkflow assetWf;
        const QString assetManifest = asmWork.filePath(QStringLiteral("asset_manifest.json"));
        assetWf.setManifestPath(assetManifest);
        assetWf.setState(assetSt);
        require(awaitMedia(assetWf.generateAssets(asmWork.absolutePath(), &cardImgCli, nullptr, false, -1)),
                "generateAssets creates bible_character.png + styled Upgrade Card icons for both products");

        const auto &genBible = assetWf.state().bible;
        require(genBible.featuredProducts.size() == 2
                    && QFileInfo::exists(genBible.featuredProducts[0].styledCardThumbPath)
                    && QFileInfo::exists(genBible.featuredProducts[1].styledCardThumbPath)
                    && genBible.featuredProducts[0].styledCardThumbPath.endsWith(QStringLiteral("card_thumb_1.png"))
                    && genBible.featuredProducts[1].styledCardThumbPath.endsWith(QStringLiteral("card_thumb_2.png")),
                "Both Coat and Heels received dedicated regenerated styledCardThumbPath files");

        const QString imgLog = QString::fromUtf8(readFile(asmWork.filePath(QStringLiteral("story_assets/img_prompts.log"))));
        require(imgLog.contains(QStringLiteral("bible_character.png"))
                    && imgLog.contains(QStringLiteral("card_thumb_1.png"))
                    && imgLog.contains(QStringLiteral("card_thumb_2.png"))
                    && imgLog.contains(QStringLiteral("IGNORE any unrelated model")),
                "Styled Upgrade Card thumbnail prompts reference video protagonist bible_character.png + film style and ignore vendor models");

        // buildUpgradeOverlayForShot MUST prefer regenerated styledCardThumbPath over raw vendor image!
        Storytelling::StoryProductionState checkThumbSt = assetWf.state();
        checkThumbSt.shots = st.shots;
        const auto styledCardCoat = Storytelling::buildUpgradeOverlayForShot(checkThumbSt, checkThumbSt.shots[1]);
        const auto styledCardHeels = Storytelling::buildUpgradeOverlayForShot(checkThumbSt, checkThumbSt.shots[2]);
        require(styledCardCoat.thumbnailPath == genBible.featuredProducts[0].styledCardThumbPath
                    && styledCardHeels.thumbnailPath == genBible.featuredProducts[1].styledCardThumbPath,
                "buildUpgradeOverlayForShot uses regenerated styledCardThumbPath instead of raw vendor photo");

        // Reload manifest and verify styledCardThumbPath persists
        Storytelling::StoryProductionState reloadedAssets;
        require(Storytelling::StoryProductionState::loadFromFile(assetManifest, &reloadedAssets)
                    && reloadedAssets.bible.featuredProducts.size() == 2
                    && reloadedAssets.bible.featuredProducts[0].styledCardThumbPath == genBible.featuredProducts[0].styledCardThumbPath
                    && reloadedAssets.bible.featuredProducts[1].styledCardThumbPath == genBible.featuredProducts[1].styledCardThumbPath,
                "styledCardThumbPath persists cleanly across manifest reload");

        // Preview rendering on clean 9:16 editorial canvas succeeds cleanly
        const QString previewPng = asmWork.filePath(QStringLiteral("card_9x16_preview.png"));
        require(UpgradeOverlayComposer::renderOverlayPreview({}, styledCardCoat, previewPng)
                    && QFileInfo::exists(previewPng),
                "renderOverlayPreview produces 9:16 preview cleanly with regenerated styled thumbnail");

        // 3b. Quota/limit detection on exitCode==0 stdout (Antigravity HTTP 429 ResourceExhausted behavior!):
        //     Must stop immediately on attempt 1, return false, emit imageCliQuotaReached with reset message!
        {
            const QDir quotaDir(base.filePath(QStringLiteral("quota_stop_check")));
            quotaDir.mkpath(QStringLiteral("."));
            const QString quotaScript = quotaDir.filePath(QStringLiteral("quota_cli.py"));
            const QString countLog = quotaDir.filePath(QStringLiteral("calls.log"));
            writeFile(quotaScript, QStringLiteral(
                "import sys\n"
                "_ = sys.stdin.read()\n"
                "with open(%1, 'a', encoding='utf-8') as f: f.write('call\\n')\n"
                "print('Could not generate image: ResourceExhausted (HTTP 429): You have exhausted your capacity on this model. Your quota will reset after 20h51m58s.')\n"
                "sys.exit(0)\n").arg(QStringLiteral("'") + countLog + QStringLiteral("'")).toUtf8());
            MockCardImgCli quotaCli;
            quotaCli.script = quotaScript;

            Storytelling::StoryProductionState qSt = st;
            qSt.bible.characterImagePath.clear();
            for (auto &fp : qSt.bible.featuredProducts) fp.styledCardThumbPath.clear();
            Storytelling::StoryProductionWorkflow qWf;
            qWf.setManifestPath(quotaDir.filePath(QStringLiteral("story_production.json")));
            qWf.setState(qSt);
            QString capturedCliName;
            QString capturedErrDetail;
            QObject::connect(&qWf, &Storytelling::StoryProductionWorkflow::imageCliQuotaReached,
                             &qWf, [&](const QString &name, const QString &detail) {
                capturedCliName = name;
                capturedErrDetail = detail;
            });
            const bool qOk = awaitMedia(qWf.generateAssets(quotaDir.absolutePath(), &quotaCli, nullptr, false, -1));
            const QStringList calls = QString::fromUtf8(readFile(countLog)).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            require(!qOk && calls.size() == 1
                        && capturedCliName == QStringLiteral("Mock Card Img CLI")
                        && capturedErrDetail.contains(QStringLiteral("20h51m58s")),
                    "Exit-0 stdout HTTP 429 quota error halts immediately on call 1 and emits imageCliQuotaReached with reset time");
        }

        // 3c. Fallback directory image recovery (matches Antigravity writing to ~/.gemini/antigravity-cli/scratch/)
        {
            const QDir fbWork(base.filePath(QStringLiteral("fallback_recovery_check")));
            const QDir fbScratch(base.filePath(QStringLiteral("fake_agy_scratch")));
            fbWork.mkpath(QStringLiteral("."));
            fbScratch.mkpath(QStringLiteral("."));
            const QString fbScript = fbWork.filePath(QStringLiteral("fb_cli.py"));
            writeFile(fbScript, QStringLiteral(
                "import os, re, sys\n"
                "prompt = sys.stdin.read()\n"
                "m = re.search(r\"as exactly '([^']+\\.png)'\", prompt)\n"
                "if m:\n"
                "    from PIL import Image\n"
                "    out = os.path.join(%1, m.group(1))\n"
                "    Image.new('RGB', (480, 480), (90, 60, 110)).save(out)\n"
                "    print(m.group(1))\n").arg(QStringLiteral("'") + fbScratch.absolutePath() + QStringLiteral("'")).toUtf8());
            class FallbackImgCli final : public AbstractCli
            {
            public:
                QString script;
                QString fallbackDir;
                QString getName() const override { return QStringLiteral("Fallback Img CLI"); }
                QString getDescription() const override { return QStringLiteral("Fallback dir test CLI"); }
                bool canGenSvg() const override { return false; }
                bool canGenImages() const override { return true; }
                bool canGenVideosFromText() const override { return false; }
                bool canGenVideoFromImages() const override { return false; }
                QString getExecutable() const override { return QStandardPaths::findExecutable(QStringLiteral("python3")); }
                QStringList promptArgs() const override { return {script}; }
                QStringList outputFallbackDirs() const override { return {fallbackDir}; }
            };
            FallbackImgCli fbCli;
            fbCli.script = fbScript;
            fbCli.fallbackDir = fbScratch.absolutePath();
            Storytelling::StoryProductionState fbSt = st;
            fbSt.shots.clear();
            fbSt.upgradeOverlay.enabled = false;
            fbSt.bible.characterImagePath.clear();
            Storytelling::StoryProductionWorkflow fbWf;
            fbWf.setManifestPath(fbWork.filePath(QStringLiteral("story_production.json")));
            fbWf.setState(fbSt);
            require(awaitMedia(fbWf.generateAssets(fbWork.absolutePath(), &fbCli, nullptr, false, -1))
                        && QFileInfo::exists(fbWf.state().bible.characterImagePath),
                    "generateAssets recovers images silently written into CLI outputFallbackDirs()");
        }

        const QString clip1 = asmWork.filePath(QStringLiteral("s02_coat.mp4"));
        const QString clip2 = asmWork.filePath(QStringLiteral("s03_heels.mp4"));
        mediaCommand("ffmpeg", {"-y", "-v", "error", "-f", "lavfi", "-i", "color=c=0x2a2438:s=360x640:r=24:d=2.2",
                                "-c:v", "libx264", "-pix_fmt", "yuv420p", clip1});
        mediaCommand("ffmpeg", {"-y", "-v", "error", "-f", "lavfi", "-i", "color=c=0x1e293b:s=360x640:r=24:d=2.2",
                                "-c:v", "libx264", "-pix_fmt", "yuv420p", clip2});

        Storytelling::StoryProductionState asmSt;
        asmSt.bible.featuredProducts = genBible.featuredProducts;
        asmSt.bible.syncLegacyPrimaryProductFields();
        asmSt.upgradeOverlay.enabled = true;
        asmSt.upgradeOverlay.visualStyle = QStringLiteral("luxury_gaming");
        asmSt.upgradeOverlay.showPrice = true;
        asmSt.upgradeOverlay.soundEffectId = QStringLiteral("pradize_unlock_01");

        Storytelling::ShotContract sCoat;
        sCoat.shotId = QStringLiteral("S02");
        sCoat.narrativeFunction = QStringLiteral("upgrade_reveal");
        sCoat.featuredProductId = fpCoat.productId;
        sCoat.featuredProductName = fpCoat.displayName;
        sCoat.targetEditDurationSec = 2.0;
        sCoat.triggerUpgradeOverlay = true;
        sCoat.state = QStringLiteral("APPROVED");
        sCoat.videoPath = clip1;

        Storytelling::ShotContract sHeels;
        sHeels.shotId = QStringLiteral("S03");
        sHeels.narrativeFunction = QStringLiteral("upgrade_reveal");
        sHeels.featuredProductId = fpHeels.productId;
        sHeels.featuredProductName = fpHeels.displayName;
        sHeels.targetEditDurationSec = 2.0;
        sHeels.triggerUpgradeOverlay = true;
        sHeels.state = QStringLiteral("APPROVED");
        sHeels.videoPath = clip2;

        asmSt.shots = {sCoat, sHeels};
        Storytelling::StoryProductionWorkflow wf;
        wf.setManifestPath(asmWork.filePath(QStringLiteral("story_production.json")));
        wf.setState(asmSt);
        const QString outMp4 = asmWork.filePath(QStringLiteral("multi_upgrade_out.mp4"));
        const QString assembled = awaitMedia(wf.assembleVideoScope(
            asmWork.absolutePath(), outMp4, Storytelling::StoryProductionWorkflow::AssemblyScope::FullCombined));
        require(!assembled.isEmpty() && QFileInfo::exists(assembled) && QFileInfo(assembled).size() > 10000,
                "Multi-product assembly composited both Coat & Heels styled upgrade cards cleanly into output MP4");
    }

    // 4. WidgetStoryStudio UI: check 2 products simultaneously, search without losing checked items, toggle invented props, check Tab 2 Shot Product combo
    {
        const QString wsDir = base.filePath(QStringLiteral("ui_multi_ws"));
        ResearchStore store(wsDir);
        require(store.setWorkspaceScope(QStringLiteral("Pradize"), {}), "set workspace brand");
        const QString coatPid = store.addManualProduct(
            QStringLiteral("Camel Wool Trench Coat"), QStringLiteral("Coat"), coatImg,
            QStringLiteral("https://example.com/coat"), 149.0, QStringLiteral("EUR"), QStringLiteral("Pradize"), QStringLiteral("COAT-01"));
        const QString heelsPid = store.addManualProduct(
            QStringLiteral("Savina Gold"), QStringLiteral("Heels"), heelsImg,
            QStringLiteral("https://example.com/heels"), 59.99, QStringLiteral("EUR"), QStringLiteral("Pradize"), QStringLiteral("SAV-01"));
        require(!coatPid.isEmpty() && !heelsPid.isEmpty(), "added 2 curated products for UI multi-select check");

        TableGenerationSettings genSettings(wsDir);
        WidgetStoryStudio studio({}, &genSettings, &store);
        studio.setProjectDir(base.filePath(QStringLiteral("ui_proj")));
        auto *readStory = studio.findChild<QPushButton *>("buttonReadFullStory");
        require(readStory && readStory->isHidden(), "No reading copy on legacy projects");
        const auto initial = studio.currentState();
        auto withStory = initial;
        withStory.storyArc = QJsonObject{{"title", "Test story"}, {"prose", "The complete beginning and ending."}};
        studio.loadState(withStory);
        require(!readStory->isHidden(), "Show the full story button on reload");
        bool readFull = false;
        QTimer::singleShot(0, &studio, [&]() {
            if (auto *dialog = QApplication::activeModalWidget())
            {
                auto *editor = dialog->findChild<QPlainTextEdit *>();
                readFull = editor && editor->isReadOnly() && editor->toPlainText() == "The complete beginning and ending.";
                dialog->close();
            }
        });
        readStory->click();
        require(readFull, "Read the original prose from the Script tab");
        studio.loadState(initial);

        auto *prodList = studio.findChild<QListWidget *>(QStringLiteral("listStoryProducts"));
        auto *searchEdit = studio.findChild<QLineEdit *>(QStringLiteral("editStoryProductSearch"));
        auto *chkInvented = studio.findChild<QCheckBox *>(QStringLiteral("checkStoryAllowInventedProps"));
        auto *comboShotProd = studio.findChild<QComboBox *>(QStringLiteral("comboStoryShotProduct"));
        auto *tableShots = studio.findChild<QTableWidget *>(QStringLiteral("tableStoryShots"));
        require(prodList && searchEdit && chkInvented && comboShotProd && tableShots,
                "Multi-product & invented-props UI controls exist in WidgetStoryStudio");
        require(prodList->count() == 3, "Custom row + 2 selected products");
        require(chkInvented->isChecked(), "Allow invented non-Pradize props checkbox defaults to checked");

        // Check BOTH Coat and Heels
        for (int i = 1; i < prodList->count(); ++i)
        {
            auto *it = prodList->item(i);
            require((it->flags() & Qt::ItemIsUserCheckable) != 0, "Selected products are checkable for multi-product selection");
            it->setCheckState(Qt::Checked);
        }
        QApplication::processEvents();
        require(studio.currentState().bible.featuredProducts.size() == 2,
                "Checking both items in listStoryProducts sets featuredProducts.size() == 2");

        // Filtering the search bar MUST preserve checked products that are temporarily hidden
        searchEdit->setText(QStringLiteral("Coat"));
        QApplication::processEvents();
        require(prodList->count() == 2 && studio.currentState().bible.featuredProducts.size() == 2,
                "Filtering search keeps all previously checked products intact");
        searchEdit->clear();
        QApplication::processEvents();

        // Click offline template button to generate multi-product plan + invented props
        auto *btnQuickTpl = studio.findChild<QPushButton *>(QStringLiteral("buttonStoryQuickTemplate"));
        require(btnQuickTpl != nullptr, "buttonStoryQuickTemplate exists");
        btnQuickTpl->click();
        QApplication::processEvents();
        require(studio.currentState().shots.size() == 4
                    && studio.currentState().bible.inventedSupportingItems.size() == 2,
                "Quick template builds 4-shot multi-product plan with invented non-Pradize props");
        require(comboShotProd->count() >= 5,
                "Tab 2 Spotlight Product combo lists Ensemble + 2 real products + 2 invented props");
        require(tableShots->columnCount() == 7
                    && tableShots->item(1, 2) && tableShots->item(2, 2)
                    && !tableShots->item(1, 2)->text().isEmpty()
                    && tableShots->item(1, 2)->text() != tableShots->item(2, 2)->text(),
                "Tab 2 Shot table displays each shot's distinct featured product");

        // Toggling invented props off clears invented items cleanly
        chkInvented->setChecked(false);
        QApplication::processEvents();
        require(!studio.currentState().bible.allowInventedSupportingItems
                    && studio.currentState().bible.inventedSupportingItems.isEmpty(),
                "Unchecking checkStoryAllowInventedProps disables & clears invented supporting items");

        // Late CLI propagation (matches MainWindow calling paneGeneration->setAvailableClis after construction!)
        class DummyImgCli final : public AbstractCli
        {
        public:
            QString getName() const override { return QStringLiteral("Dummy Image CLI"); }
            QString getDescription() const override { return QStringLiteral("Image-capable CLI"); }
            bool canGenSvg() const override { return false; }
            bool canGenImages() const override { return true; }
            bool canGenVideosFromText() const override { return false; }
            bool canGenVideoFromImages() const override { return false; }
            QString getExecutable() const override { return QStringLiteral("true"); }
        };
        MockMultiProductCli textCli;
        DummyImgCli imgCli;
        auto *comboPromptCli = studio.findChild<QComboBox *>(QStringLiteral("comboStoryPromptCli"));
        auto *comboImageCli = studio.findChild<QComboBox *>(QStringLiteral("comboStoryImageCli"));
        auto *comboModelLook = studio.findChild<QComboBox *>(QStringLiteral("comboStoryProtagonistLook"));
        auto *progressBar = studio.findChild<QProgressBar *>(QStringLiteral("progressStoryStudio"));
        require(progressBar != nullptr && progressBar->isTextVisible(),
                "Story Studio displays a progress bar over the Studio Log");
        require(comboModelLook != nullptr
                    && comboModelLook->currentText().contains(QStringLiteral("American-Spanish mix")),
                "Model look combo defaults to European/American (American-Spanish mix) casting");
        require(comboPromptCli && comboImageCli && comboPromptCli->count() == 0 && comboImageCli->count() == 0,
                "CLI combos start empty when constructed without CLIs");
        studio.setAvailableClis({&textCli, &imgCli});
        require(comboPromptCli->count() == 2 && comboImageCli->count() == 1
                    && comboPromptCli->currentText() == QStringLiteral("Mock Multi-Product CLI")
                    && comboImageCli->currentText() == QStringLiteral("Dummy Image CLI"),
                "setAvailableClis populates Writer and Keyframe CLI combos cleanly");
        {
            QSettings settings;
            settings.setValue("storyStudio/reviewer", imgCli.getName());
            studio.setAvailableClis({&textCli, &imgCli});
            auto *jury = studio.findChild<QComboBox *>("comboStoryJuryCli");
            auto *visual = studio.findChild<QComboBox *>("comboStoryVisualQaCli");
            require(jury && visual && jury->currentText() == imgCli.getName()
                    && visual->currentText() == imgCli.getName(), "Legacy reviewer initializes both roles");
            jury->setCurrentText(textCli.getName());
            visual->setCurrentIndex(0);
            auto roles = WidgetStoryStudio::savedReviewClis({&textCli, &imgCli}, &textCli);
            require(roles.storyJury == &textCli && roles.visualQa == &textCli,
                    "Same as writer overrides the legacy choice");
            visual->setCurrentText(imgCli.getName());
            studio.setAvailableClis({&imgCli, &textCli});
            roles = WidgetStoryStudio::savedReviewClis({&imgCli, &textCli}, &imgCli);
            require(jury->currentText() == textCli.getName() && visual->currentText() == imgCli.getName()
                    && roles.storyJury == &textCli && roles.visualQa == &imgCli,
                    "Studio and batch restore separate jury and visual reviewer after CLI refresh");
            settings.remove("storyStudio/reviewer");
            settings.remove("storyStudio/storyJuryCli");
            settings.remove("storyStudio/visualQaCli");
        }

        // Simplified 1-click continuous button + collapsible Advanced drawer + 2-Step dynamic labels
        auto *btnContinuous = studio.findChild<QPushButton *>(QStringLiteral("buttonStoryRunContinuous"));
        auto *btnToggleAdv = studio.findChild<QPushButton *>(QStringLiteral("buttonStoryToggleAdvanced"));
        auto *advDrawer = studio.findChild<QGroupBox *>(QStringLiteral("widgetStoryAdvancedDrawer"));
        auto *btnQuickP2 = studio.findChild<QPushButton *>(QStringLiteral("buttonStoryQuickPart2"));
        auto *chkTwoStep = studio.findChild<QCheckBox *>(QStringLiteral("checkStoryTeaserMode"));
        auto *spinCardDur = studio.findChild<QDoubleSpinBox *>(QStringLiteral("spinStoryCardDurationSec"));
        require(btnContinuous && btnToggleAdv && advDrawer && btnQuickP2 && chkTwoStep && spinCardDur,
                "Continuous pipeline button, Advanced drawer toggle, Quick Part 2, 2-Step checkbox, and Card Duration spinbox exist");
        require(qAbs(spinCardDur->value() - 3.6) < 0.05 && qAbs(UpgradeOverlayComposer::UpgradeOverlaySpec{}.durationSec - 3.6) < 0.05,
                "Upgrade Card display duration defaults to 3.6s (+2s readability)");
        require(btnContinuous->text().contains(QStringLiteral("Generate Story Video"))
                    && !advDrawer->isVisible()
                    && !btnToggleAdv->isChecked()
                    && !btnQuickP2->isVisible(),
                "Tab 1 shows Generate Story Video and Tab 4 starts with Advanced drawer & Part 2 hidden");
        chkTwoStep->setChecked(true);
        QApplication::processEvents();
        require(btnContinuous->text().contains(QStringLiteral("Generate Part 1"))
                    && !btnQuickP2->isHidden(),
                "Checking 2-Step switches main CTA to Generate Part 1 and reveals Quick Part 2 button");
        btnToggleAdv->click();
        QApplication::processEvents();
        require(!advDrawer->isHidden() && btnToggleAdv->isChecked(),
                "Clicking Advanced toggle reveals developer controls drawer cleanly");
    }

    // 5. Direct Attempt-1 frames_to_video anchor, Continuous Batch Mode & Auto-Close Browser on finish
    {
        class AnchorContinuousFakeGen final : public AbstractVideoGenerator
        {
        public:
            struct CallRecord
            {
                QString prompt;
                QStringList images;
                QString imageInputMode;
            };
            mutable QList<CallRecord> calls;
            mutable int stopWorkerCalls = 0;

            QString getId() const override { return QStringLiteral("test-anchor-cont-flow"); }
            QString getName() const override { return QStringLiteral("Anchor Continuous Fake Flow"); }
            QList<SettingSpec> availableSettings() const override
            {
                return {
                    {QStringLiteral("closeBrowserOnFinish"), QStringLiteral("Close browser when finished"), true}
                };
            }
            Capabilities capabilities() const override
            {
                Capabilities c;
                c.supportsSubjectReferenceImages = true;
                c.supportsStartEndFrames = true;
                c.supportsStrictFirstFrameLock = true;
                return c;
            }
            mutable int quotaFailuresRemaining = 0;
            void stopWorker() override
            {
                ++stopWorkerCalls;
                AbstractVideoGenerator::stopWorker();
            }
            QCoro::Task<Result> generate(const QString &prompt, const QStringList &images,
                                         const QString &outputDir, const QVariantMap &settings) const override
            {
                CallRecord rec;
                rec.prompt = prompt;
                rec.images = images;
                rec.imageInputMode = settings.value(QStringLiteral("imageInputMode")).toString();
                calls.append(rec);
                co_await QCoro::sleepFor(std::chrono::milliseconds(5));

                if (quotaFailuresRemaining > 0)
                {
                    --quotaFailuresRemaining;
                    Result qr;
                    qr.quotaExceeded = true;
                    qr.retryable = false;
                    qr.errorMessage = QStringLiteral("Google Flow: You've reached your usage limit (try again in 45 minutes).");
                    co_return qr;
                }

                QDir().mkpath(outputDir);
                const QString outMp4 = QDir(outputDir).filePath(
                    QStringLiteral("clip_%1.mp4").arg(calls.size()));
                const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
                QProcess proc;
                proc.start(ffmpeg, {
                    QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"),
                    QStringLiteral("-f"), QStringLiteral("lavfi"),
                    QStringLiteral("-i"), QStringLiteral("color=c=0x334155:s=160x288:r=15:d=1.6"),
                    QStringLiteral("-c:v"), QStringLiteral("libx264"), QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
                    outMp4
                });
                proc.waitForFinished(10000);

                Result r;
                r.videoPath = outMp4;
                r.promptSubmitted = true;
                co_return r;
            }
        };

        AnchorContinuousFakeGen fakeFlow;
        AbstractVideoGenerator::Recorder recFlow(&fakeFlow);

        const QDir contWork(base.filePath(QStringLiteral("anchor_continuous_check")));
        contWork.mkpath(QStringLiteral("."));
        const QString startPng = contWork.filePath(QStringLiteral("S02_start.png"));
        {
            QImage kf(160, 288, QImage::Format_RGB32);
            kf.fill(QColor(QStringLiteral("#4c1d95")));
            require(kf.save(startPng), "save S02 start keyframe");
        }

        // 5a. Direct Attempt-1 frames_to_video anchor: if a shot marked ingredients_to_video already has an approved startFramePath,
        //     start straight in frames_to_video on Attempt 1 (0 wasted ingredients attempts!) and auto-close browser on finish!
        {
            const QString qaScript = contWork.filePath(QStringLiteral("qa_anchor.py"));
            writeFile(qaScript, QStringLiteral(
                "import json, sys\n"
                "_ = sys.stdin.read()\n"
                "out = {'status': 'APPROVED', 'productAccuracy': 96, 'characterConsistency': 95,\n"
                "       'motionQuality': 92, 'narrativeExecution': 94, 'defects': [],\n"
                "       'repairAction': 'APPROVE', 'trimToSec': 0.0, 'repairInstruction': '',\n"
                "       'summary': 'Exact zipper-free boot anchored cleanly from frame 1'}\n"
                "print(json.dumps(out))\n").toUtf8());

            class AnchorQaCli final : public AbstractCli
            {
            public:
                QString script;
                QString getName() const override { return QStringLiteral("Anchor QA CLI"); }
                QString getDescription() const override { return QStringLiteral("Anchor test QA"); }
                bool canGenSvg() const override { return false; }
                bool canGenImages() const override { return false; }
                bool canGenVideosFromText() const override { return false; }
                bool canGenVideoFromImages() const override { return false; }
                QString getExecutable() const override { return QStandardPaths::findExecutable(QStringLiteral("python3")); }
                QStringList promptArgs() const override { return {script}; }
            };
            AnchorQaCli qaCli;
            qaCli.script = qaScript;

            Storytelling::StoryProductionState aSt;
            aSt.generatorId = fakeFlow.getId();
            aSt.bible.characterImagePath = startPng;
            Storytelling::ShotContract s02;
            s02.shotId = QStringLiteral("S02");
            s02.narrativeFunction = QStringLiteral("upgrade_reveal");
            s02.generationMode = QStringLiteral("ingredients_to_video");
            s02.startFramePath = startPng;
            s02.startFrameApproved = true;
            s02.videoPrompt = QStringLiteral("Close-up of velvet boots stepping smoothly");
            s02.maxAttempts = 3;
            s02.targetEditDurationSec = 1.4;
            aSt.shots = {s02};

            Storytelling::StoryProductionWorkflow aWf;
            aWf.setManifestPath(contWork.filePath(QStringLiteral("anchor_manifest.json")));
            aWf.setState(aSt);

            const bool ok = awaitMedia(aWf.produceSingleShot(0, contWork.absolutePath(), nullptr, &qaCli, nullptr, false));
            require(ok, "Shot with existing startFramePath succeeds directly on Attempt 1 in frames_to_video");
            require(aWf.state().shots[0].generationMode == QLatin1String("frames_to_video"),
                    "Shot generationMode was automatically upgraded to frames_to_video before Attempt 1");
            require(fakeFlow.calls.size() == 1
                        && fakeFlow.calls[0].imageInputMode == QLatin1String("frames")
                        && !fakeFlow.calls[0].images.isEmpty()
                        && fakeFlow.calls[0].images.first() == startPng,
                    "Attempt 1 immediately locked strictly to frames mode with S02_start.png (0 wasted ingredients credits!)");
            require(fakeFlow.stopWorkerCalls == 1,
                    "Standalone shot auto-closed browser session via stopWorker() when finished");
        }

        // 5b. Continuous batch mode (continueOnEscalation=true): browser stays open across all 3 shots and closes ONCE at batch end!
        {
            fakeFlow.calls.clear();
            fakeFlow.stopWorkerCalls = 0;
            const QString qaContScript = contWork.filePath(QStringLiteral("qa_cont.py"));
            writeFile(qaContScript, QStringLiteral(
                "import json, sys\n"
                "prompt = sys.stdin.read()\n"
                "if 'of shot S02 ' in prompt:\n"
                "    out = {'status': 'REJECTED', 'productAccuracy': 55, 'characterConsistency': 85,\n"
                "           'motionQuality': 80, 'narrativeExecution': 80,\n"
                "           'defects': [{'code': 'PRODUCT_GEOMETRY_DRIFT', 'severity': 'CRITICAL', 'startSec': 0.5, 'endSec': 1.2,\n"
                "                        'description': 'Minor buckle shimmer on S02', 'confidence': 0.9}],\n"
                "           'repairAction': 'RETRY_SAME', 'trimToSec': 0.0,\n"
                "           'repairInstruction': 'Keep buckle sharp', 'summary': 'Minor buckle shimmer on S02'}\n"
                "else:\n"
                "    out = {'status': 'APPROVED', 'productAccuracy': 95, 'characterConsistency': 94,\n"
                "           'motionQuality': 92, 'narrativeExecution': 93, 'defects': [],\n"
                "           'repairAction': 'APPROVE', 'trimToSec': 0.0, 'repairInstruction': '',\n"
                "           'summary': 'Clean clip'}\n"
                "print(json.dumps(out))\n").toUtf8());

            class ContQaCli final : public AbstractCli
            {
            public:
                QString script;
                QString getName() const override { return QStringLiteral("Cont QA CLI"); }
                QString getDescription() const override { return QStringLiteral("Continuous batch QA"); }
                bool canGenSvg() const override { return false; }
                bool canGenImages() const override { return false; }
                bool canGenVideosFromText() const override { return false; }
                bool canGenVideoFromImages() const override { return false; }
                QString getExecutable() const override { return QStandardPaths::findExecutable(QStringLiteral("python3")); }
                QStringList promptArgs() const override { return {script}; }
            };
            ContQaCli contQa;
            contQa.script = qaContScript;

            Storytelling::StoryProductionState cSt;
            cSt.generatorId = fakeFlow.getId();
            cSt.upgradeOverlay.enabled = false;
            for (int idx = 1; idx <= 3; ++idx)
            {
                Storytelling::ShotContract sh;
                sh.shotId = QStringLiteral("S0%1").arg(idx);
                sh.narrativeFunction = (idx == 2) ? QStringLiteral("upgrade_reveal") : QStringLiteral("payoff");
                sh.generationMode = QStringLiteral("frames_to_video");
                sh.startFramePath = startPng;
                sh.startFrameApproved = true;
                sh.videoPrompt = QStringLiteral("Shot %1 motion").arg(sh.shotId);
                sh.maxAttempts = (idx == 2) ? 1 : 2;
                sh.targetEditDurationSec = 1.3;
                cSt.shots.append(sh);
            }

            Storytelling::StoryProductionWorkflow cWf;
            cWf.setManifestPath(contWork.filePath(QStringLiteral("cont_manifest.json")));
            cWf.setState(cSt);

            const bool batchOk = awaitMedia(cWf.runProduction(
                contWork.absolutePath(), nullptr, &contQa, nullptr,
                /*teaserOnly=*/false, /*respectHumanGate=*/false, /*continueOnEscalation=*/true));
            require(batchOk, "Continuous runProduction finishes all 3 shots without halting on escalated S02");
            require(fakeFlow.stopWorkerCalls == 1,
                    "Batch runProduction kept browser open across all 3 shots and closed it ONCE at batch end");
            require(cWf.state().shots[0].state == QLatin1String("APPROVED")
                        && cWf.state().shots[1].state == QLatin1String("ESCALATED")
                        && cWf.state().shots[2].state == QLatin1String("APPROVED"),
                    "S01 APPROVED, S02 ESCALATED (flagged for batch feedback), S03 APPROVED seamlessly");
            require(QFileInfo::exists(cWf.state().shots[1].videoPath)
                        && QFileInfo::exists(cWf.state().shots[1].lastFrameImagePath),
                    "Escalated S02 keeps playable MP4 and extracted lastFrameImagePath for S03 chaining & draft preview");
            require(QFileInfo::exists(contWork.filePath(QStringLiteral("story_shots/S03/ref_prev_shot_last_frame.png"))),
                    "S03 Vision QA staged S02 last_frame.png for inter-shot continuity verification");

            const QString draftMp4 = contWork.filePath(QStringLiteral("cont_draft_preview.mp4"));
            const QString assembled = awaitMedia(cWf.assembleVideoScope(
                contWork.absolutePath(), draftMp4, Storytelling::StoryProductionWorkflow::AssemblyScope::FullCombined));
            require(!assembled.isEmpty() && QFileInfo::exists(assembled) && QFileInfo(assembled).size() > 5000,
                    "Draft preview assembles cleanly with all 3 clips (including QA-flagged S02) for single-pass feedback");

            // Respect closeBrowserOnFinish=false when user explicitly disables auto-close
            TableGenerationSettings keepOpenSettings(contWork.absolutePath());
            for (int r = 0; r < keepOpenSettings.rowCount(); ++r)
            {
                const QString genName = keepOpenSettings.data(keepOpenSettings.index(r, TableGenerationSettings::IND_GENERATOR), Qt::DisplayRole).toString();
                const QString settingLbl = keepOpenSettings.data(keepOpenSettings.index(r, TableGenerationSettings::IND_SETTING), Qt::DisplayRole).toString();
                if (genName == fakeFlow.getName() && settingLbl.contains(QStringLiteral("Close browser")))
                {
                    keepOpenSettings.setData(keepOpenSettings.index(r, TableGenerationSettings::IND_VALUE), false, Qt::EditRole);
                }
            }
            require(!keepOpenSettings.settingsFor(fakeFlow.getId()).value(QStringLiteral("closeBrowserOnFinish"), true).toBool(),
                    "TableGenerationSettings updated closeBrowserOnFinish=false");
            fakeFlow.stopWorkerCalls = 0;
            require(awaitMedia(cWf.produceSingleShot(0, contWork.absolutePath(), &keepOpenSettings, &contQa, nullptr, true)),
                    "Re-running shot with closeBrowserOnFinish=false succeeds");
            require(fakeFlow.stopWorkerCalls == 0,
                    "closeBrowserOnFinish=false keeps browser open after Story Studio finishes");
        }

        // 5c. 60-120s Voiced DramaBox Engine: multi-character cast, 1-2 x 5s upgrades, native spoken Flow prompts,
        //     pure-C++ mood-curve drama score + FFmpeg sidechaincompress voice ducking, and auto-selecting UI!
        {
            const QDir dramaDir(base.filePath(QStringLiteral("dramabox_voiced_check")));
            dramaDir.mkpath(QStringLiteral("."));

            Storytelling::StoryProductionState dSt;
            dSt.storyId = QStringLiteral("check_dramabox_1");
            dSt.templateId = QStringLiteral("dramabox_voiced_episode");
            dSt.generatorId = fakeFlow.getId();
            dSt.bible.featuredProducts = {fpCoat, fpHeels};
            dSt.bible.syncLegacyPrimaryProductFields();
            dSt.upgradeOverlay.enabled = true;
            dSt.upgradeOverlay.visualStyle = QStringLiteral("luxury_gaming");
            dSt.upgradeOverlay.showPrice = true;

            Storytelling::StoryPlanner::buildFallbackPlan(dSt);
            require(dSt.shots.size() >= 14 && dSt.shots.size() <= 18,
                    "DramaBox episode builds 14-18 shots for 60-120s full story arc");
            double totalEditSec = 0.0;
            int upgradeShots = 0;
            int spokenShots = 0;
            for (const auto &sh : dSt.shots)
            {
                totalEditSec += sh.targetEditDurationSec;
                if (sh.triggerUpgradeOverlay)
                {
                    ++upgradeShots;
                    require(qAbs(sh.targetEditDurationSec - 5.0) <= 0.6,
                            "DramaBox upgrade beat stays crisp (~5.0s each)");
                }
                if (!sh.spokenDialogue.isEmpty()) ++spokenShots;
            }
            require(totalEditSec >= 65.0 && totalEditSec <= 115.0,
                    "DramaBox episode total runtime falls squarely in 60-120s window");
            require(upgradeShots == 2,
                    "DramaBox episode includes exactly 2 crisp ~5s Pradize outfit upgrades for 2 products");
            require(spokenShots >= 10 && dSt.enableSpokenDialogue && dSt.enableSubtitles
                        && dSt.musicPreset == QLatin1String("dramabox_cinematic"),
                    "DramaBox episode enables English spoken dialogue, TikTok subtitles, and dramabox_cinematic score");
            require(dSt.bible.cast.size() == 3 && !dSt.bible.cast[0].voiceProfile.isEmpty()
                        && !dSt.bible.cast[1].voiceProfile.isEmpty() && !dSt.bible.cast[2].voiceProfile.isEmpty(),
                    "DramaBox bible defines 3 recurring cast members with locked voice profiles");
            require(dSt.teaserStopAfterShotIndex == 6,
                    "DramaBox 2-Step cliffhanger split sits naturally at end of Act 2 (Shot 7)");

            // Verify persistence of multi-character cast, spokenDialogue, audioMood, musicPreset
            const QString dramaManifest = dramaDir.filePath(QStringLiteral("story_production.json"));
            require(dSt.saveToFile(dramaManifest), "save DramaBox manifest");
            Storytelling::StoryProductionState dReload;
            require(Storytelling::StoryProductionState::loadFromFile(dramaManifest, &dReload)
                        && dReload.bible.cast.size() == 3
                        && dReload.enableSpokenDialogue
                        && dReload.musicPreset == QLatin1String("dramabox_cinematic")
                        && !dReload.shots[0].spokenDialogue.isEmpty()
                        && dReload.shots[0].characterIds.size() == 2,
                    "DramaBox cast, dialogue, speaker, audioMood & musicPreset survive JSON reload");

            // Verify multi-character cast portrait generation + pre-upgrade wardrobe guard
            const QString castImgLog = dramaDir.filePath(QStringLiteral("cast_prompts.log"));
            const QString castImgScript = dramaDir.filePath(QStringLiteral("cast_img_cli.py"));
            writeFile(castImgScript, QStringLiteral(
                "import os, re, sys\n"
                "prompt = sys.stdin.read()\n"
                "with open(%1, 'a', encoding='utf-8') as f: f.write(prompt + '\\n===END===\\n')\n"
                "m = re.search(r\"as exactly '([^']+\\.png)'\", prompt)\n"
                "if m:\n"
                "    from PIL import Image\n"
                "    out = os.path.join(os.getcwd(), m.group(1))\n"
                "    Image.new('RGB', (360, 640), (65, 50, 85)).save(out)\n"
                "    print(m.group(1))\n").arg(QStringLiteral("'") + castImgLog + QStringLiteral("'")).toUtf8());
            class DramaImgCli final : public AbstractCli
            {
            public:
                QString script;
                QString getName() const override { return QStringLiteral("Drama Img CLI"); }
                QString getDescription() const override { return QStringLiteral("Drama cast img test CLI"); }
                bool canGenSvg() const override { return false; }
                bool canGenImages() const override { return true; }
                bool canGenVideosFromText() const override { return false; }
                bool canGenVideoFromImages() const override { return false; }
                QString getExecutable() const override { return QStandardPaths::findExecutable(QStringLiteral("python3")); }
                QStringList promptArgs() const override { return {script}; }
            };
            DramaImgCli dramaImgCli;
            dramaImgCli.script = castImgScript;

            // Keep only S01 (pre-upgrade speaking shot) + S08 (upgrade beat) for a super-fast asset & spoken-prompt check!
            Storytelling::StoryProductionState miniDrama = dReload;
            miniDrama.shots = {dReload.shots[0], dReload.shots[7]};
            Storytelling::StoryProductionWorkflow dWf;
            dWf.setManifestPath(dramaDir.filePath(QStringLiteral("mini_drama.json")));
            dWf.setState(miniDrama);
            require(awaitMedia(dWf.generateAssets(dramaDir.absolutePath(), &dramaImgCli, nullptr, false, -1)),
                    "DramaBox generateAssets creates protagonist + co-star cast portraits + card icons + keyframes");
            require(QFileInfo::exists(dWf.state().bible.cast[1].referenceImagePath)
                        && QFileInfo::exists(dWf.state().bible.cast[2].referenceImagePath),
                    "Co-star portraits (char_rival.png & char_vip.png) generated cleanly");
            const QString castLogText = QString::fromUtf8(readFile(castImgLog));
            require(castLogText.contains(QStringLiteral("PRE-UPGRADE STORY SCENE"))
                        && castLogText.contains(QStringLiteral("char_rival.png")),
                    "Act 1 pre-upgrade keyframe references rival portrait and blocks premature upgraded Pradize pieces");

            // Verify spoken dialogue & voice profile injection vs. silent ambient beat in Flow prompt!
            fakeFlow.calls.clear();
            require(awaitMedia(dWf.produceSingleShot(0, dramaDir.absolutePath(), nullptr, nullptr, nullptr, false)),
                    "DramaBox speaking shot S01 generates cleanly");
            // Verify Google Flow quota auto-wait, clear logging, zero burned creative attempts, and auto-resume!
            require(Storytelling::StoryProductionWorkflow::computeVideoQuotaWaitSeconds(
                        QStringLiteral("Usage limit reached, try again in 45 minutes"), 1) == 45 * 60 + 60,
                    "Quota parser honors explicit relative reset duration + 60s margin");
            require(Storytelling::StoryProductionWorkflow::computeVideoQuotaWaitSeconds(
                        QStringLiteral("Daily credit limit reached"), 1) == 30 * 60,
                    "Daily/credit quota uses 30m probe on wait #1");
            require(Storytelling::StoryProductionWorkflow::computeVideoQuotaWaitSeconds(
                        QStringLiteral("Daily credit limit reached"), 2) == 60 * 60,
                    "Daily/credit quota uses 60m probe on wait #2+");
            require(Storytelling::StoryProductionWorkflow::computeVideoQuotaWaitSeconds(
                        QStringLiteral("Usage limit reached"), 1) == 15 * 60,
                    "Rolling usage limit starts at 15m backoff");

            QStringList quotaLogs;
            QObject::connect(&dWf, &Storytelling::StoryProductionWorkflow::progress,
                             &dWf, [&quotaLogs](const QString &msg) { quotaLogs << msg; });
            dWf.setQuotaRetryDelayMsForTesting(30);
            fakeFlow.quotaFailuresRemaining = 1;
            fakeFlow.stopWorkerCalls = 0;
            require(awaitMedia(dWf.produceSingleShot(1, dramaDir.absolutePath(), nullptr, nullptr, nullptr, false)),
                    "DramaBox shot S08 pauses on Google Flow quota and auto-resumes when quota returns");
            const QString joinedQuotaLogs = quotaLogs.join(QLatin1Char('\n'));
            require(joinedQuotaLogs.contains(QStringLiteral("GOOGLE FLOW QUOTA REACHED"))
                        && joinedQuotaLogs.contains(QStringLiteral("Pausing automatically until Google Flow quota returns"))
                        && joinedQuotaLogs.contains(QStringLiteral("Google Flow quota is back! Resumed cleanly")),
                    "Quota pause, waiting schedule, and automatic resume are all written clearly to the logs");
            require(dWf.state().shots[1].attemptsUsed == 1,
                    "Quota wait does not burn creative shot attempts");
            require(fakeFlow.stopWorkerCalls >= 1,
                    "Idle Flow browser is closed during quota wait");
            dWf.setQuotaRetryDelayMsForTesting(-1);
            require(fakeFlow.calls.size() == 3
                        && fakeFlow.calls[0].prompt.contains(QStringLiteral("Spoken dialogue & natural synchronized lip-sync (English (US))"))
                        && fakeFlow.calls[0].prompt.contains(dWf.state().bible.cast[1].voiceProfile)
                        && fakeFlow.calls[0].prompt.contains(dWf.state().shots[0].spokenDialogue),
                    "Speaking shot injects English (US) lip-sync directive, locked actor voiceProfile, and exact line");
            require(fakeFlow.calls[1].prompt.contains(QStringLiteral("Ambient cinematic sound only")),
                    "Non-speaking upgrade beat enforces ambient-only audio without random gibberish speech");

            // Verify pure-C++ drama score synthesis + FFmpeg sidechaincompress voice auto-ducking composition!
            const QString scoreWav = dramaDir.filePath(QStringLiteral("drama_score_test.wav"));
            QString scoreErr;
            const QList<UpgradeOverlayComposer::MoodSegment> moods{
                {0.0, 2.0, QStringLiteral("tension")},
                {2.0, 4.0, QStringLiteral("upgrade")},
                {4.0, 6.0, QStringLiteral("triumph")}
            };
            require(UpgradeOverlayComposer::synthesizeDramaScore(QStringLiteral("dramabox_cinematic"), 6.0, moods, scoreWav, &scoreErr)
                        && QFileInfo::exists(scoreWav) && QFileInfo(scoreWav).size() > 500000,
                    "Pure-C++ synthesizeDramaScore produces valid 48kHz stereo WAV score");

            const QString voicedClip = dramaDir.filePath(QStringLiteral("voiced_base.mp4"));
            mediaCommand("ffmpeg", {"-y", "-v", "error",
                                    "-f", "lavfi", "-i", "color=c=0x1e293b:s=360x640:r=24:d=4.5",
                                    "-f", "lavfi", "-i", "sine=frequency=440:duration=4.5:sample_rate=48000",
                                    "-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "aac", "-ac", "2", voicedClip});
            UpgradeOverlayComposer::ComposeRequest dComp;
            dComp.inputVideoPath = voicedClip;
            dComp.outputVideoPath = dramaDir.filePath(QStringLiteral("dramabox_ducked_out.mp4"));
            dComp.musicAudioPath = scoreWav;
            dComp.musicVolume = 0.16;
            dComp.duckMusicUnderDialogue = true;
            UpgradeOverlayComposer::TextCue dCue;
            dCue.text = QStringLiteral("Excuse me — this is a private VIP gala.");
            dCue.startSec = 0.2;
            dCue.endSec = 3.8;
            dComp.textCues << dCue;
            const auto dCompRes = awaitMedia(UpgradeOverlayComposer::compose(dComp));
            require(dCompRes.error.isEmpty() && QFileInfo::exists(dCompRes.outputPath) && dCompRes.appliedAudio && dCompRes.appliedOverlay,
                    "UpgradeOverlayComposer composited voiced video + TikTok subtitle + sidechain-ducked drama score cleanly");

            // Verify WidgetStoryStudio auto-enables Actor Voices + Subtitles + DramaBox Score AND inherits single Workspace Language!
            ResearchStore dStore(dramaDir.absolutePath());
            require(dStore.workspaceLanguage() == QLatin1String("English (US)"),
                    "Workspace language defaults to English (US)");
            TableGenerationSettings dUiSettings(dramaDir.absolutePath());
            PaneSettings dPaneSettings(&dUiSettings, nullptr, nullptr, &dStore);
            auto *comboWsLang = dPaneSettings.findChild<QComboBox *>(QStringLiteral("comboWorkspaceLanguage"));
            auto *btnSaveWs = dPaneSettings.findChild<QPushButton *>(QStringLiteral("buttonSaveWorkspaceScope"));
            require(comboWsLang && btnSaveWs, "PaneSettings exposes comboWorkspaceLanguage");
            comboWsLang->setCurrentText(QStringLiteral("French"));
            btnSaveWs->click();
            QApplication::processEvents();
            require(dStore.workspaceLanguage() == QLatin1String("French"),
                    "PaneSettings persists Workspace/Language into settings.ini");
            ResearchStore dStoreReloaded(dramaDir.absolutePath());
            require(dStoreReloaded.workspaceLanguage() == QLatin1String("French"),
                    "Workspace language survives ResearchStore reload from settings.ini");

            WidgetStoryStudio dStudio({}, &dUiSettings, &dStoreReloaded);
            dStudio.setProjectDir(dramaDir.filePath(QStringLiteral("ui_drama_proj")));
            auto *comboTpl = dStudio.findChild<QComboBox *>(QStringLiteral("comboStoryTemplate"));
            auto *chkVoices = dStudio.findChild<QCheckBox *>(QStringLiteral("checkStorySpokenDialogue"));
            auto *chkSubs = dStudio.findChild<QCheckBox *>(QStringLiteral("checkStorySubtitles"));
            auto *comboMusic = dStudio.findChild<QComboBox *>(QStringLiteral("comboStoryMusicPreset"));
            require(comboTpl && chkVoices && chkSubs && comboMusic,
                    "DramaBox UI controls (Template, Actor voices, Subtitles, Drama music) exist");
            require(dStudio.currentState().dialogueLanguage == QLatin1String("French")
                        && chkVoices->text().contains(QStringLiteral("French")),
                    "WidgetStoryStudio automatically locks story dialogueLanguage to workspace language");
            const int dbIdx = comboTpl->findData(QStringLiteral("dramabox_voiced_episode"));
            require(dbIdx >= 0, "DramaBox Voiced Drama template is listed in Template combo");
            comboTpl->setCurrentIndex(dbIdx);
            QApplication::processEvents();
            require(chkVoices->isChecked() && chkSubs->isChecked()
                        && comboMusic->currentData().toString() == QLatin1String("dramabox_cinematic"),
                    "Selecting DramaBox template automatically enables Actor voices, Subtitles & DramaBox Score");

            // 8. 5+ Min Multi-Part Micro-Drama: Multi-Location, Multi-Day Outfit Looks, Co-Brand (Zara + Pradize), Speakerphone & 5-Min Score
            const int longIdx = comboTpl->findData(QStringLiteral("dramabox_long_microdrama"));
            require(longIdx >= 0, "DramaBox 5+ Min Long Micro-Drama template is listed in Template combo");
            comboTpl->setCurrentIndex(longIdx);
            QApplication::processEvents();
            auto *comboDelivery = dStudio.findChild<QComboBox *>(QStringLiteral("comboStoryDeliveryParts"));
            auto *comboPartFilter = dStudio.findChild<QComboBox *>(QStringLiteral("comboStoryFilmstripPartFilter"));
            auto *btnStar = dStudio.findChild<QPushButton *>(QStringLiteral("buttonStoryPickSeriesStar"));
            require(comboDelivery && comboPartFilter && btnStar,
                    "3-Part delivery selector, Filmstrip part filter, and Reuse Star button exist");
            require(comboDelivery->currentData().toInt() == 3,
                    "Selecting 5+ min Micro-Drama template automatically selects 3 Parts delivery");

            Storytelling::StoryProductionState longSt;
            longSt.templateId = QStringLiteral("dramabox_long_microdrama");
            longSt.deliveryParts = 3;
            longSt.teaserMode = true;
            longSt.upgradeOverlay.enabled = true;
            longSt.seriesStarImagePath = QStringLiteral("/tmp/fake_star.png");

            Storytelling::FeaturedProduct zaraBag;
            zaraBag.productId = QStringLiteral("zara_bag_1");
            zaraBag.displayName = QStringLiteral("Structured Tote Bag");
            zaraBag.productType = QStringLiteral("Bag");
            zaraBag.brand = QStringLiteral("Zara");
            zaraBag.priceText = QStringLiteral("59.95 €");
            Storytelling::FeaturedProduct pradCoat;
            pradCoat.productId = QStringLiteral("prad_coat_1");
            pradCoat.displayName = QStringLiteral("Sofia Fur Coat");
            pradCoat.productType = QStringLiteral("Coat");
            pradCoat.brand = QStringLiteral("Pradize");
            pradCoat.priceText = QStringLiteral("189.00 €");
            Storytelling::FeaturedProduct pradHeels;
            pradHeels.productId = QStringLiteral("prad_heels_1");
            pradHeels.displayName = QStringLiteral("Velvet Stiletto Heels");
            pradHeels.productType = QStringLiteral("Heels");
            pradHeels.brand = QStringLiteral("Pradize");
            pradHeels.priceText = QStringLiteral("79.90 €");
            longSt.bible.featuredProducts = {zaraBag, pradCoat, pradHeels};
            longSt.bible.locations = {
                {QStringLiteral("loc_plaza"), QStringLiteral("Modern Downtown Plaza"), QStringLiteral("Glass towers & stone walk"), QStringLiteral("Crisp afternoon sun"), {}, false},
                {QStringLiteral("loc_restaurant"), QStringLiteral("Michelin Fine Dining"), QStringLiteral("Candlelit marble tables"), QStringLiteral("Warm amber evening"), {}, false}
            };
            longSt.bible.outfitLooks = {
                {QStringLiteral("before"), QStringLiteral("Part 1 — Before"), QStringLiteral("Plain sweater & flats"), {}},
                {QStringLiteral("look_1"), QStringLiteral("Day 1 — Upgrade"), QStringLiteral("Zara bag + Sofia Coat + Velvet Heels"),
                 {QStringLiteral("zara_bag_1"), QStringLiteral("prad_coat_1"), QStringLiteral("prad_heels_1")}}
            };

            Storytelling::StoryPlanner::buildFallbackPlan(longSt);
            require(longSt.effectiveDeliveryParts() == 3, "Long micro-drama fallback sets 3 delivery parts");
            const auto r1 = longSt.shotRangeForPart(1);
            const auto r2 = longSt.shotRangeForPart(2);
            const auto r3 = longSt.shotRangeForPart(3);
            require(r1.first == 0 && r1.second == r2.first && r2.second == r3.first && r3.second == longSt.shots.size(),
                    "3-Part shot ranges partition all shots contiguously with no gaps or overlaps");

            // Test Co-Brand Upgrade Cards (ZARA first -> PRADIZE next) & speakerphone round-trip
            Storytelling::ShotContract shZara;
            shZara.shotId = QStringLiteral("S10");
            shZara.partNumber = 2;
            shZara.locationId = QStringLiteral("loc_restaurant");
            shZara.outfitLookId = QStringLiteral("look_1");
            shZara.speakerMode = QStringLiteral("speakerphone");
            shZara.featuredProductId = QStringLiteral("zara_bag_1");
            shZara.triggerUpgradeOverlay = true;
            bool invFlag = false;
            const auto zaraCard = Storytelling::buildUpgradeOverlayForShot(longSt, shZara, &invFlag);
            require(!invFlag && zaraCard.enabled && zaraCard.brandName == QLatin1String("ZARA"),
                    "Partner anchor product displays its own ZARA brand badge on Upgrade Card");
            Storytelling::ShotContract shPrad = shZara;
            shPrad.featuredProductId = QStringLiteral("prad_coat_1");
            const auto pradCard = Storytelling::buildUpgradeOverlayForShot(longSt, shPrad, &invFlag);
            require(!invFlag && pradCard.enabled && pradCard.brandName == QLatin1String("PRADIZE"),
                    "Pradize product displays PRADIZE brand badge right alongside anchor brand");

            longSt.shots.first().locationId = QStringLiteral("loc_plaza");
            longSt.shots.first().speakerMode = QStringLiteral("speakerphone");
            const QString longJsonPath = dramaDir.filePath(QStringLiteral("long_microdrama.json"));
            require(longSt.saveToFile(longJsonPath), "Long micro-drama state saves cleanly");
            Storytelling::StoryProductionState longReloaded;
            require(Storytelling::StoryProductionState::loadFromFile(longJsonPath, &longReloaded),
                    "Long micro-drama state reloads cleanly");
            require(longReloaded.bible.locations.size() == 2
                        && longReloaded.bible.outfitLooks.size() == 2
                        && longReloaded.shots.first().locationId == QLatin1String("loc_plaza")
                        && longReloaded.shots.first().speakerMode == QLatin1String("speakerphone")
                        && longReloaded.seriesStarImagePath == QLatin1String("/tmp/fake_star.png"),
                    "Locations, OutfitLooks, Speakerphone mode, and Series Star portrait survive JSON round-trip");

            // Verify 5-minute (300s) background score synthesis no longer truncates at 240s!
            const QString longScoreWav = dramaDir.filePath(QStringLiteral("long_score_300s.wav"));
            QString longScoreErr;
            require(UpgradeOverlayComposer::synthesizeDramaScore(
                        QStringLiteral("dramabox_cinematic"), 300.0,
                        {{0.0, 100.0, QStringLiteral("humiliation")},
                         {100.0, 200.0, QStringLiteral("upgrade")},
                         {200.0, 300.0, QStringLiteral("triumph")}},
                        longScoreWav, &longScoreErr),
                    "Synthesizes full 5-minute (300s) DramaBox stereo score without 240s truncation");
            require(QFileInfo(longScoreWav).size() > 50 * 1024 * 1024,
                    "300s 48kHz 16-bit stereo WAV has expected full 5-minute PCM length (~57.6 MB)");

            // Verify AI Auto-Pick Products from Curated List (1 Zara anchor + Pradize pieces!)
            auto *chkAutoPick = dStudio.findChild<QCheckBox *>(QStringLiteral("checkStoryAutoPickProducts"));
            require(chkAutoPick != nullptr, "WidgetStoryStudio exposes checkStoryAutoPickProducts checkbox");
            Storytelling::StoryProductionState autoSt;
            autoSt.templateId = QStringLiteral("dramabox_long_microdrama");
            autoSt.deliveryParts = 3;
            autoSt.autoSelectProductsFromCatalog = true;
            Storytelling::FeaturedProduct pradDress;
            pradDress.productId = QStringLiteral("prad_dress_1");
            pradDress.displayName = QStringLiteral("Noir Velvet Dress");
            pradDress.productType = QStringLiteral("Dress");
            pradDress.brand = QStringLiteral("Pradize");
            const QList<Storytelling::FeaturedProduct> catalogPool = {pradCoat, pradHeels, zaraBag, pradDress};
            // Fallback auto-selection puts anchor brand (Zara) FIRST + diverse Pradize categories
            Storytelling::StoryPlanner::applyCatalogAutoSelection(autoSt, catalogPool);
            require(autoSt.bible.featuredProducts.size() == 4
                        && autoSt.bible.featuredProducts.first().brand == QLatin1String("Zara"),
                    "Auto-pick prioritizes anchor brand (Zara) first followed by diverse Pradize products");
            // Explicit AI selectedProductIds order is honored cleanly
            Storytelling::StoryProductionState aiPickSt;
            aiPickSt.autoSelectProductsFromCatalog = true;
            Storytelling::StoryPlanner::applyCatalogAutoSelection(
                aiPickSt, catalogPool, {QStringLiteral("zara_bag_1"), QStringLiteral("prad_heels_1")});
            require(aiPickSt.bible.featuredProducts.size() == 2
                        && aiPickSt.bible.featuredProducts[0].productId == QLatin1String("zara_bag_1")
                        && aiPickSt.bible.featuredProducts[1].productId == QLatin1String("prad_heels_1"),
                    "AI-chosen selectedProductIds hydrate exact real products with brand & photos");
        }
    }

    std::cout << "Multi-product Story Video, Attempt-1 Anchor, Auto-Close Browser, DramaBox Voiced Engine & Simplified UI checks passed.\n";
}

static void checkProjectArchiveAndOrder(const QDir &root)
{
    const QDir workDir(root.filePath(QStringLiteral("archive_order_work")));
    workDir.mkpath(QStringLiteral("."));
    const QString prevWd = WorkingDirectoryManager::instance()->workingDir().absolutePath();
    WorkingDirectoryManager::instance()->setWorkingDir(workDir);

    {
        TreeProperties properties(workDir.filePath(QStringLiteral("properties.json")));
        TreeProperties archive(workDir.filePath(QStringLiteral("properties_archive.json")));
        TableVideos videos(workDir.absolutePath());
        TableGenerationSettings settings(workDir.absolutePath());
        PreferredHashtags hashtags(workDir.absolutePath());
        PromptLessons lessons(workDir.absolutePath());
        FavoriteHooks hooks(workDir.absolutePath());
        FavoriteVideoPrompts prompts(workDir.absolutePath());
        SavedPrompts saved(workDir.absolutePath());

        // Pre-populate 3 projects with explicit Created timestamps (oldest -> newest)
        {
            TableProjects seed(workDir.absolutePath());
            const int rOld = seed.addProject({}, {}, QStringLiteral("Old Project"), QStringLiteral("hook-old"));
            const int rMid = seed.addProject({}, {}, QStringLiteral("Mid Project"), QStringLiteral("hook-mid"));
            const int rNew = seed.addProject({}, {}, QStringLiteral("New Project"), QStringLiteral("hook-new"));
            seed.setData(seed.index(rOld, TableProjects::IND_CREATED), QStringLiteral("2026-01-01T10:00:00Z"));
            seed.setData(seed.index(rMid, TableProjects::IND_CREATED), QStringLiteral("2026-06-01T10:00:00Z"));
            seed.setData(seed.index(rNew, TableProjects::IND_CREATED), QStringLiteral("2026-12-01T10:00:00Z"));
        }

        QWidget window;
        PaneGeneration pane(&properties, &archive, &videos, &settings, &hashtags,
                            &lessons, &hooks, &prompts, &saved, &window);

        auto *table = pane.findChild<QTableView *>(QStringLiteral("tableViewProjects"));
        auto *btnArchive = pane.findChild<QPushButton *>(QStringLiteral("buttonProjectArchive"));
        auto *chkShowArchived = pane.findChild<QCheckBox *>(QStringLiteral("checkBoxShowArchived"));
        auto *editKeyword = pane.findChild<QLineEdit *>(QStringLiteral("lineEditKeyword"));
        require(table && btnArchive && chkShowArchived && editKeyword,
                "PaneGeneration exposes project table, Archive button, Show archived checkbox, and keyword edit");
        require(!chkShowArchived->isChecked(), "Show archived checkbox is unchecked by default");
        require(btnArchive->text() == QStringLiteral("Archive"), "Archive button label defaults to Archive");
        require(table->isColumnHidden(TableProjects::IND_ARCHIVED), "Archived column is hidden");

        // 1. Order: most recently created on top -> oldest at bottom
        require(table->model()->rowCount() == 3, "all 3 active projects visible initially");
        require(table->model()->data(table->model()->index(0, TableProjects::IND_NAME)).toString() == QStringLiteral("New Project"),
                "most recently created project is on top (row 0)");
        require(table->model()->data(table->model()->index(1, TableProjects::IND_NAME)).toString() == QStringLiteral("Mid Project"),
                "middle created project is in row 1");
        require(table->model()->data(table->model()->index(2, TableProjects::IND_NAME)).toString() == QStringLiteral("Old Project"),
                "oldest created project is at bottom (row 2)");

        // Verify QDataWidgetMapper maps through proxy to the correct source row
        require(editKeyword->text() == QStringLiteral("New Project"),
                "topmost newest project is selected on startup and mapped to Source form");
        table->setCurrentIndex(table->model()->index(2, TableProjects::IND_NAME));
        require(editKeyword->text() == QStringLiteral("Old Project"),
                "selecting bottom row maps to Old Project in Source form");

        // 2. Creating a brand-new project places it on top (proxy row 0), even on same-second tie-break
        const int rBrandNew1 = pane.projectsModel()->addProject({}, {}, QStringLiteral("Brand New 1"), {});
        const int rBrandNew2 = pane.projectsModel()->addProject({}, {}, QStringLiteral("Brand New 2"), {});
        require(table->model()->rowCount() == 5, "two newly added projects appear immediately");
        require(table->model()->data(table->model()->index(0, TableProjects::IND_NAME)).toString() == QStringLiteral("Brand New 2"),
                "latest created project is placed at top (same-second tie-break puts newer source row first)");
        require(table->model()->data(table->model()->index(1, TableProjects::IND_NAME)).toString() == QStringLiteral("Brand New 1"),
                "second latest created project is at row 1");
        require(table->model()->data(table->model()->index(4, TableProjects::IND_NAME)).toString() == QStringLiteral("Old Project"),
                "oldest project remains at the very bottom");
        Q_UNUSED(rBrandNew1);
        Q_UNUSED(rBrandNew2);

        // 3. Archive selected project -> hides it when Show archived is unchecked
        table->setCurrentIndex(table->model()->index(0, TableProjects::IND_NAME)); // Brand New 2
        btnArchive->click();
        require(table->model()->rowCount() == 4, "archiving hides project while Show archived is unchecked");
        require(table->model()->data(table->model()->index(0, TableProjects::IND_NAME)).toString() == QStringLiteral("Brand New 1"),
                "next most recent active project moves to top");

        // 4. Toggle "Show archived" ON -> archived project reappears in its chronological spot, button toggles to Unarchive
        chkShowArchived->setChecked(true);
        require(table->model()->rowCount() == 5, "checking Show archived reveals archived project");
        require(table->model()->data(table->model()->index(0, TableProjects::IND_NAME)).toString() == QStringLiteral("Brand New 2"),
                "archived project appears in its newest-first position when Show archived is checked");
        table->setCurrentIndex(table->model()->index(0, TableProjects::IND_NAME));
        require(btnArchive->text() == QStringLiteral("Unarchive"),
                "selecting an archived project switches button label to Unarchive");

        // 5. Uncheck "Show archived" while archived project is selected -> hides it and cleanly moves selection
        chkShowArchived->setChecked(false);
        require(table->model()->rowCount() == 4, "unchecking Show archived hides archived project again");
        require(pane.currentProjectRow() >= 0 && !pane.projectsModel()->isArchived(pane.currentProjectRow()),
                "selection moves cleanly to an active project when Show archived is unchecked");
        require(btnArchive->text() == QStringLiteral("Archive"),
                "button label returns to Archive when an active project is selected");

        // 6. Persistence across reload: archived flag survives CSV reload
        {
            TableProjects reloaded(workDir.absolutePath());
            require(reloaded.rowCount() == 5, "all 5 projects persist on disk");
            int archivedCount = 0;
            for (int r = 0; r < reloaded.rowCount(); ++r)
            {
                if (reloaded.isArchived(r))
                {
                    ++archivedCount;
                    require(reloaded.data(reloaded.index(r, TableProjects::IND_NAME)).toString() == QStringLiteral("Brand New 2"),
                            "archived state persisted for Brand New 2");
                }
            }
            require(archivedCount == 1, "exactly 1 project persisted as archived");
        }

        // 7. Unarchive restores project so it remains visible when Show archived is unchecked
        chkShowArchived->setChecked(true);
        table->setCurrentIndex(table->model()->index(0, TableProjects::IND_NAME));
        require(btnArchive->text() == QStringLiteral("Unarchive"), "button says Unarchive");
        btnArchive->click();
        require(btnArchive->text() == QStringLiteral("Archive"), "button reverts to Archive after unarchiving");
        chkShowArchived->setChecked(false);
        require(table->model()->rowCount() == 5, "unarchived project stays visible when Show archived is unchecked");
    }

    if (!prevWd.isEmpty())
    {
        WorkingDirectoryManager::instance()->setWorkingDir(QDir(prevWd));
    }
    std::cout << "Project archive & newest-first order checks passed.\n";
}

int main(int argc, char **argv)
{
    if (!qEnvironmentVariableIsSet("QT_FFMPEG_DECODING_HW_DEVICE_TYPES"))
    {
        qputenv("QT_FFMPEG_DECODING_HW_DEVICE_TYPES", ",");
    }
    QApplication app(argc, argv);
    QTemporaryDir temporary;
    require(temporary.isValid(), "temporary working directory");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temporary.path());
    QApplication::setOrganizationName("QuantumSocialChecks");
    QApplication::setApplicationName("GenerationChecks");
    try
    {
        const QDir root(temporary.path());
        WorkingDirectoryManager::instance()->setWorkingDir(root);
        FakeGenerator generator;
        AbstractVideoGenerator::Recorder registration(&generator);
        if (app.arguments().contains("--wardrobe-review-handoff"))
        {
            checkWardrobeReviewHandoff(root);
            return 0;
        }
        if (app.arguments().contains("--project-archive"))
        {
            checkProjectArchiveAndOrder(root);
            return 0;
        }
        if (app.arguments().contains("--overnight-story"))
        {
            checkContinuousOvernightNoPause(root);
            return 0;
        }
        if (app.arguments().contains("--story-template"))
        {
            checkVideoStoryTemplates(root);
            return 0;
        }
        if (app.arguments().contains("--world3d"))
        {
            checkWorld3dWorkflow(root);
            return 0;
        }
        if (qEnvironmentVariableIsSet("QS_STORIES_ONLY"))
        {
            checkPradizeStorytellingAndProducts(root);
            checkMultiProductAndInventedProps(root);
            return 0;
        }
        const bool onlyMethodRegistry = app.arguments().contains("--method-registry");
        if (!onlyMethodRegistry)
        {
        checkResearch(root);
        if (qEnvironmentVariableIsSet("QS_RESEARCH_ONLY")) return 0;
        checkVideoStoryTemplates(root);
        checkRecipes(root);
        checkPropertyRetrieveStatistics(root);
        TreeProperties properties(root.filePath("properties.json"));
        TreeProperties archive(root.filePath("archive.json"));
        TableVideos videos(root.path());
        TableGenerationSettings settings(root.path());
        PreferredHashtags hashtags(root.path());
        PromptLessons lessons(root.path());
        FavoriteHooks hooks(root.path());
        FavoriteVideoPrompts prompts(root.path());
        SavedPrompts saved(root.path());
        checkPlan(saved);
        checkMultiVideoPromptManagement(saved);
        checkMultiVideoPropertySelection(properties, videos, saved);
        checkExtraPromptPhrase();
        checkDialogHooksPickQuote(root);
        checkInspirationModelsAndPane(root);
        checkLastUpdateColumn(root);

        TableProjects projects(root.path());
        const int row = projects.addProject({}, {}, "Test project", {});
        const QUuid projectId = projects.projectId(row);
        const QList<QUuid> propertyIds{QUuid::createUuid()};
        const QUuid seedId = videos.addVideo(propertyIds, {}, "original", projectId);
        const QString seedCode = videos.recordFromId(seedId)->shortCode;
        const QDir seedDir = projects.generationDir(row, seedCode);
        const QDir seedTemp = projects.generationTempDir(row, seedCode);
        writeFile(seedDir.filePath("take.mp4"), "fixture");
        writeFile(seedTemp.filePath("generation_prompt.txt"), "Exact prompt. Video format: vertical (9:16).");
        writeFile(root.filePath("second.png"), "second image");
        VideoGenerationRecipe seed{"test-backend", "Exact prompt. Video format: vertical (9:16).",
            {root.filePath("source.png"), root.filePath("second.png")}, {{"quality", 7}}};
        QString error;
        require(seed.save(seedTemp, &error), "save initial configuration");

        QWidget window;
        PaneGeneration pane(&properties, &archive, &videos, &settings, &hashtags,
                            &lessons, &hooks, &prompts, &saved, &window);
        pane.selectProjectRow(row);
        auto *tree = pane.findChild<QTreeWidget *>("treeViewGenerations");
        require(tree->topLevelItemCount() == 1, "seed generation listed");
        tree->setCurrentItem(tree->topLevelItem(0));
        require(tree->topLevelItem(0)->childCount() > 0, "generation has child items including prompt");
        auto *promptChild = tree->topLevelItem(0)->child(0);
        require(promptChild->data(0, PaneGeneration::RoleIsPromptItem).toBool(), "child item is prompt item");
        require(promptChild->data(0, PaneGeneration::RolePromptText).toString() == QStringLiteral("Exact prompt."), "prompt text is clean without format suffix");
        require(promptChild->isFirstColumnSpanned(), "prompt child item spans all columns");
        tree->setCurrentItem(promptChild);
        require(QMetaObject::invokeMethod(&pane, "_copySelectedGenerationPrompt", Qt::DirectConnection), "copy prompt shortcut invoked on single video");
        require(QGuiApplication::clipboard()->text() == QStringLiteral("Exact prompt."), "copied prompt to clipboard");
        auto *again = pane.findChild<QPushButton *>("buttonGenerateAgain");
        require(again->isEnabled(), "repeat enabled for saved video");

        answerRepeatDialog(3, false);
        again->click();
        require(generator.calls.isEmpty(), "cancel dialog creates no jobs");

        answerRepeatDialog(3);
        again->click();
        waitForBatch(pane);
        require(generator.calls.size() == 3, "exactly three backend calls");
        require(videos.recordsForProject(projectId).size() == 4, "three separate records");
        require(QSet<QString>(generator.outputs.begin(), generator.outputs.end()).size() == 3,
                "isolated job directories");
        for (const auto &call : generator.calls)
        {
            require(call.prompt == seed.prompt, "unchanged prompt");
            require(call.imagePaths.size() == 2, "both source images included");
            require(call.settings.value("quality").toInt() == 7, "saved backend setting");
            require(call.settings.value("preservePrompt").toBool(), "disable prompt rewriting");
        }
        for (const auto *record : videos.recordsForProject(projectId))
        {
            require(record->propertyValueIds == propertyIds, "same A/B configuration");
            VideoGenerationRecipe replay;
            require(VideoGenerationRecipe::load(projects.generationTempDir(row, record->shortCode),
                                                 &replay, &error), "each output remains repeatable");
            require(readFile(replay.imagePaths[0]) == "original source", "first image preserved");
            require(readFile(replay.imagePaths[1]) == "second image", "second image preserved");
        }

        generator.calls.clear();
        generator.fail = true;
        answerRepeatDialog(3);
        again->click();
        waitForBatch(pane);
        require(generator.calls.size() == 1, "failure stops remaining jobs");
        require(videos.recordsForProject(projectId).size() == 4, "failure creates no record");
        generator.fail = false;

        generator.calls.clear();
        generator.onCall = [&]() {
            QTimer::singleShot(0, [&]() {
                for (auto *button : window.findChildren<QPushButton *>())
                {
                    if (button->text().contains("Cancel") && button->isVisible()) button->click();
                }
            });
        };
        answerRepeatDialog(3);
        again->click();
        waitForBatch(pane);
        require(generator.calls.size() == 1, "cancel stops queued jobs");
        require(videos.recordsForProject(projectId).size() == 5, "cancel preserves completed take");
        generator.onCall = {};
        generator.calls.clear();
        generator.browserFailures = 1;
        answerRepeatDialog(2);
        again->click();
        waitForBatch(pane);
        require(generator.calls.size() == 3, "lost browser retries current job, then runs next job");
        require(videos.recordsForProject(projectId).size() == 7, "browser failure still yields two requested videos");
        require(generator.calls[0].prompt == generator.calls[1].prompt
                && generator.calls[0].imagePaths == generator.calls[1].imagePaths
                && generator.calls[0].settings == generator.calls[1].settings,
                "browser recovery preserves all inputs");

        generator.calls.clear();
        generator.browserFailures = 5;
        answerRepeatDialog(2);
        again->click();
        waitForBatch(pane);
        require(generator.calls.size() == 3, "browser recovery is bounded to two retries");
        require(videos.recordsForProject(projectId).size() == 7, "exhausted recovery creates no record");

        generator.calls.clear();
        generator.browserFailures = 0;
        generator.rejectionFailures = 1;
        answerRepeatDialog(1);
        again->click();
        waitForBatch(pane);
        require(generator.calls.size() == 2, "rejection in repeat mode retries with softened variant");
        require(generator.calls[0].prompt == seed.prompt, "first repeat attempt uses exact prompt");
        require(generator.calls[1].prompt != seed.prompt
                && generator.calls[1].prompt.endsWith(QStringLiteral("Video format: vertical (9:16).")),
                "second repeat attempt softens prompt while preserving format suffix");
        require(videos.recordsForProject(projectId).size() == 8, "rejection recovery saves completed take");

        generator.calls.clear();
        generator.browserFailures = 1;
        generator.onCall = [&]() {
            QTimer::singleShot(0, [&]() {
                for (auto *button : window.findChildren<QPushButton *>())
                {
                    if (button->text().contains("Cancel") && button->isVisible()) button->click();
                }
            });
        };
        answerRepeatDialog(2);
        again->click();
        waitForBatch(pane);
        require(generator.calls.size() == 1, "cancel prevents browser recovery and further jobs");
        require(readFile(seedTemp.filePath("generation_prompt.txt")) == seed.prompt.toUtf8(),
                "original generation untouched");

        // Test optional extra prompt lineEdit in PaneGeneration
        auto *lineEditExtra = pane.findChild<QLineEdit *>("lineEditExtraPrompt");
        require(lineEditExtra != nullptr, "lineEditExtraPrompt found in pane");
        require(lineEditExtra->isEnabled(), "lineEditExtraPrompt enabled when generation selected");

        auto findSeedItem = [&]() -> QTreeWidgetItem * {
            for (int i = 0; i < tree->topLevelItemCount(); ++i)
            {
                if (tree->topLevelItem(i)->text(0) == seedCode) return tree->topLevelItem(i);
            }
            return nullptr;
        };

        // 1. Enter text in pane's lineEditExtraPrompt
        tree->setCurrentItem(findSeedItem());
        lineEditExtra->setText(QStringLiteral("cinematic lighting, ultra detailed"));
        generator.calls.clear();
        answerRepeatDialog(1);
        again->click();
        waitForBatch(pane);
        require(generator.calls.size() == 1, "run generation with extra prompt");
        require(generator.calls[0].prompt == QStringLiteral("Exact prompt. cinematic lighting, ultra detailed. Video format: vertical (9:16)."),
                "prompt correctly includes extra phrase before format suffix");
        require(lineEditExtra->text() == QStringLiteral("cinematic lighting, ultra detailed"), "lineEdit keeps current extra phrase");

        // 2. Change extra prompt via DialogGenerateAgain
        tree->setCurrentItem(findSeedItem());
        generator.calls.clear();
        answerRepeatDialog(1, true, QStringLiteral("night scene, neon glow"));
        again->click();
        waitForBatch(pane);
        require(generator.calls.size() == 1, "run generation with dialog-updated extra prompt");
        require(generator.calls[0].prompt == QStringLiteral("Exact prompt. night scene, neon glow. Video format: vertical (9:16)."),
                "prompt correctly uses dialog extra phrase");
        require(lineEditExtra->text() == QStringLiteral("night scene, neon glow"),
                "pane lineEdit is updated with dialog value");

        // 3. Clear extra prompt and regenerate
        tree->setCurrentItem(findSeedItem());
        lineEditExtra->clear();
        generator.calls.clear();
        answerRepeatDialog(1);
        again->click();
        waitForBatch(pane);
        require(generator.calls.size() == 1, "run generation with cleared extra prompt");
        require(generator.calls[0].prompt == seed.prompt, "prompt restored to original seed prompt");

        checkMultiVideo(root);
        checkRegeneratedStepOrder(root);
        checkStepSelectionGates();
        checkVideoClips(root);
        checkMultiVideoIdentity(pane, videos, root);
        checkMultiGeneratorRoutingAndFlow(root);
        checkStartFrameContinuityAndCardSuppression(root);
        checkPradizeStorytellingAndProducts(root);
        checkWorkspaceBrandScopeAndPricingFilter(root);
        checkDynamicCliModelSelection();
        checkContinuousOvernightNoPause(root);
        checkMultiProductAndInventedProps(root);
        } // end if (!onlyMethodRegistry)

        // Verify Recorder-based Generation Methods, supportsAutoGeneration(), dynamic 4th method UI,
        // zero-wait "Add" generation, and lazy publish-time DialogHooks (10 options) / CreativeCaptionService.
        {
            const QDir regDir(root.filePath(QStringLiteral("method_registry_and_lazy_captions")));
            regDir.mkpath(QStringLiteral("."));
            const QString previousWd = WorkingDirectoryManager::instance()->workingDir().absolutePath();
            WorkingDirectoryManager::instance()->open(regDir.path());

            // 1. Built-in Recorder registrations & supportsAutoGeneration()
            require(AbstractGenerationMethod::methodById(QStringLiteral("single")) != nullptr,
                    "single method registered");
            require(AbstractGenerationMethod::methodById(QStringLiteral("multi_video")) != nullptr,
                    "multi_video method registered");
            require(AbstractGenerationMethod::methodById(QStringLiteral("story")) != nullptr,
                    "story method registered");
            require(AbstractGenerationMethod::methodById(QStringLiteral("world_3d")) != nullptr,
                    "world_3d 4th method registered");
            require(AbstractGenerationMethod::isAutoGenerationAvailable(QStringLiteral("single")),
                    "single supports automatic batch generation");
            require(AbstractGenerationMethod::isAutoGenerationAvailable(QStringLiteral("multi_video")),
                    "multi_video supports automatic batch generation");
            require(!AbstractGenerationMethod::isAutoGenerationAvailable(QStringLiteral("story")),
                    "story long video workflow is excluded from automatic batch generation");
            require(!AbstractGenerationMethod::isAutoGenerationAvailable(QStringLiteral("world_3d")),
                    "world_3d long video workflow is excluded from automatic batch generation");

            const QString sampleImg = regDir.filePath(QStringLiteral("sample_shoe.png"));
            {
                QImage img(120, 180, QImage::Format_RGB32);
                img.fill(Qt::darkRed);
                require(img.save(sampleImg), "save sample_shoe.png");
            }
            const QString spyLogPath = regDir.filePath(QStringLiteral("spy_cli_calls.log"));
            const QString spyScriptPath = regDir.filePath(QStringLiteral("spy_hooks_cli.py"));
            writeFile(spyScriptPath, QStringLiteral(
                "import json, sys\n"
                "prompt = sys.stdin.read()\n"
                "with open(%1, 'a', encoding='utf-8') as lf:\n"
                "    lf.write(prompt.replace('\\n', ' ')[:200] + '\\n')\n"
                "if 'videoPrompts' in prompt:\n"
                "    print(json.dumps({'videoPrompts': [\n"
                "        'Generate a video: AI motion slot 1.',\n"
                "        'Generate a video: AI motion slot 2.',\n"
                "        'Generate a video: AI motion slot 3.'\n"
                "    ]}))\n"
                "elif '\"hook\":' in prompt and '\"hooks\"' not in prompt:\n"
                "    print(json.dumps({'hook': 'Would you wear these red heels?',\n"
                "                      'description': 'Statement red heels styled for evening dinner. #redheels #highheels #ootd'}))\n"
                "else:\n"
                "    hooks = [{'hook': f'Catchy hook option {i}?',\n"
                "              'description': f' chic red heels outfit idea {i}. #redheels #highheels #fashionshoes #ootd'}\n"
                "             for i in range(1, 11)]\n"
                "    print(json.dumps({'hooks': hooks}))\n")
                .arg(QStringLiteral("'") + spyLogPath + QStringLiteral("'")).toUtf8());

            class SpyCaptionCli final : public AbstractCli
            {
            public:
                QString scriptPath;
                QString getName() const override { return QStringLiteral("Spy Caption CLI"); }
                QString getDescription() const override { return QStringLiteral("Mock CLI for lazy caption checks"); }
                bool canGenSvg() const override { return false; }
                bool canGenImages() const override { return true; }
                bool canGenVideosFromText() const override { return false; }
                bool canGenVideoFromImages() const override { return false; }
                QString getExecutable() const override { return QStandardPaths::findExecutable(QStringLiteral("python3")); }
                QStringList promptArgs() const override { return {scriptPath}; }
            };
            // Declared BEFORE rPane so spyCli strictly outlives rPane and any async QProcess callbacks
            SpyCaptionCli spyCli;
            spyCli.scriptPath = spyScriptPath;

            TreeProperties rProps(regDir.filePath(QStringLiteral("props.json")));
            const QModelIndex bgProp = rProps.addProperty(QStringLiteral("Background"));
            rProps.addValue(bgProp, QStringLiteral("Marble"), QStringLiteral("on a marble floor"));
            TreeProperties rArch(regDir.filePath(QStringLiteral("arch.json")));
            TableVideos rVids(regDir.path());
            TableGenerationSettings rSettings(regDir.path());
            PreferredHashtags rTags(regDir.path());
            rTags.setHashtags({QStringLiteral("#highheels"), QStringLiteral("#fashionshoes"),
                               QStringLiteral("#ootd"), QStringLiteral("#outfitinspo")});
            PromptLessons rLessons(regDir.path());
            FavoriteHooks rFavHooks(regDir.path());
            FavoriteVideoPrompts rFavPrompts(regDir.path());
            SavedPrompts rSaved(regDir.path());
            ResearchStore rStore(regDir.path());
            TableAccounts rAccounts(regDir.path());

            QWidget rHostWindow;
            PaneGeneration rPane(&rProps, &rArch, &rVids, &rSettings, &rTags,
                                 &rLessons, &rFavHooks, &rFavPrompts, &rSaved,
                                 &rHostWindow, nullptr, &rStore);
            rPane.setAvailableClis({&spyCli});

            QJsonObject storyOnlyBatch{
                {QStringLiteral("includeImage"), false},
                {QStringLiteral("includeCarousel"), false},
                {QStringLiteral("includeVideo"), false},
                {QStringLiteral("includeStoryVideo"), true},
                {QStringLiteral("products"), QJsonArray{QJsonObject{{QStringLiteral("title"), QStringLiteral("Shoe")}}}}
            };
            require(!rPane.startAutoBatch(storyOnlyBatch),
                    "startAutoBatch rejects story-only batch when supportsAutoGeneration() is false");

            // Verify PaneWorkflow hides/disables story format checkbox when supportsAutoGeneration() is false
            {
                PanePublishing tmpPub(&rAccounts, rPane.projectsModel(), &rVids, {&spyCli}, nullptr, &rTags, &rFavHooks);
                PaneWorkflow wfPane(&rAccounts, &rStore, nullptr, &rPane, &tmpPub, &rVids, {&spyCli}, &rFavHooks, nullptr, &rTags);
                auto *chkStory = wfPane.findChild<QCheckBox *>(QStringLiteral("checkWorkflowFormatStoryVideo"));
                require(chkStory != nullptr, "checkWorkflowFormatStoryVideo exists");
                require(!chkStory->isEnabled() && !chkStory->isChecked() && chkStory->isHidden(),
                        "Storytelling checkbox disabled and hidden in PaneWorkflow automatic generation");
            }

            // 2. Built-in 4th Method ("world_3d") & dynamic 5th Overflow Method adaptation via scoped Recorder
            require(rPane.findChild<QPushButton *>(QStringLiteral("buttonProjectAdd")) != nullptr,
                    "Single Add button dynamically created");
            require(rPane.findChild<QPushButton *>(QStringLiteral("buttonProjectAddMultiVideo")) != nullptr,
                    "Multi-video Add button dynamically created");
            require(rPane.findChild<QPushButton *>(QStringLiteral("buttonProjectAddStory")) != nullptr,
                    "Story Video Add button dynamically created");
            auto *btnBuiltInWorld3d = rPane.findChild<QPushButton *>(QStringLiteral("buttonProjectAddWorld3d"));
            auto *studioBuiltInWorld3d = rPane.findChild<QWidget *>(QStringLiteral("widgetEmbeddedWorld3dStudio"));
            require(btnBuiltInWorld3d != nullptr, "Built-in 4th method (world_3d) Add button dynamically created");
            require(studioBuiltInWorld3d != nullptr, "Built-in 4th method (world_3d) embedded studio mounted dynamically");
            require(TableProjects::formatTypeLabel(QStringLiteral("world_3d")) == QStringLiteral("3D World"),
                    "TableProjects resolves built-in 4th method display name");

            btnBuiltInWorld3d->click();
            const int wBuiltInRow = rPane.currentProjectRow();
            require(wBuiltInRow >= 0 && rPane.projectsModel()->projectType(wBuiltInRow) == QStringLiteral("world_3d"),
                    "clicking built-in 4th method Add button creates world_3d project");
            auto *rightStackBuiltIn = rPane.findChild<QStackedWidget *>(QStringLiteral("stackedGenerationRightMode"));
            require(rightStackBuiltIn && rightStackBuiltIn->currentWidget() == studioBuiltInWorld3d,
                    "selecting built-in world_3d project activates its embedded studio workspace");
            rPane.projectsModel()->removeProject(wBuiltInRow);

            {
                // Test >4 methods overflow menu & dynamic removal with a scoped 5th method
                class DummyFifthMethod final : public AbstractGenerationMethod
                {
                public:
                    QString getId() const override { return QStringLiteral("fifth_extra"); }
                    QString getDisplayName() const override { return QStringLiteral("Fifth Extra"); }
                    int sortOrder() const override { return 50; }
                    QString defaultProjectNamePrefix() const override { return QStringLiteral("Fifth Extra"); }
                    bool supportsAutoGeneration() const override { return false; }
                };

                class DummyFifthUi final : public AbstractGenerationMethodUi
                {
                public:
                    QString methodId() const override { return QStringLiteral("fifth_extra"); }
                    QString addButtonLabel() const override { return QStringLiteral("Fifth Extra"); }
                    QString addButtonObjectName() const override { return QStringLiteral("buttonProjectAddFifth"); }
                    bool hasCustomWorkspace() const override { return true; }
                    QString workspaceButtonLabel() const override { return QStringLiteral("Fifth Studio"); }
                    QWidget *createWorkspaceWidget(GenerationPaneHost &, QWidget *parent) override
                    {
                        auto *w = new QWidget(parent);
                        w->setObjectName(QStringLiteral("widgetEmbeddedFifthStudio"));
                        return w;
                    }
                    void onAddProjectClicked(GenerationPaneHost &) override {}
                    void onGenerateClicked(GenerationPaneHost &, int) override {}
                };
                DummyFifthMethod m5;
                AbstractGenerationMethod::Recorder recM5(&m5);
                DummyFifthUi ui5;
                AbstractGenerationMethodUi::Recorder recUi5(&ui5);
                rPane.rebuildGenerationMethodUi();
                require(rPane.findChild<QToolButton *>(QStringLiteral("buttonProjectAddMoreMenu")) != nullptr,
                        "5th method automatically creates compact 'Add more' overflow menu");
                require(rPane.findChild<QWidget *>(QStringLiteral("widgetEmbeddedFifthStudio")) != nullptr,
                        "5th method custom studio mounted dynamically");
            }

            // Leaving scope unregistered m5/ui5 — rebuild UI and verify clean removal!
            rPane.rebuildGenerationMethodUi();
            require(rPane.findChild<QWidget *>(QStringLiteral("widgetEmbeddedFifthStudio")) == nullptr,
                    "unregistering 5th method prunes its workspace widget");
            require(rPane.findChild<QToolButton *>(QStringLiteral("buttonProjectAddMoreMenu")) == nullptr,
                    "overflow menu disappears once method count returns to <= 4");

            // 3. Human-saved long video ("story") joins PanePublishing eligible pool automatically
            {
                const int storyRow = rPane.projectsModel()->addStoryProject(QStringLiteral("Manual Drama"), sampleImg);
                const QUuid storyProjId = rPane.projectsModel()->projectId(storyRow);
                const QUuid storyVidId = rVids.addVideo({}, {}, QStringLiteral("original"), storyProjId);
                const QString storyCode = rVids.recordFromId(storyVidId)->shortCode;
                const QDir storyGenDir = rPane.projectsModel()->generationDir(storyRow, storyCode);
                writeFile(storyGenDir.filePath(QStringLiteral("story_video.mp4")), "human-rendered long story mp4");

                PanePublishing pubCheck(&rAccounts, rPane.projectsModel(), &rVids, {&spyCli}, nullptr, &rTags, &rFavHooks);
                const auto eligible = pubCheck.collectEligibleCreatives(10, true);
                bool foundStory = false;
                for (const auto &ec : eligible)
                {
                    if (ec.shortCode == storyCode)
                    {
                        foundStory = true;
                        break;
                    }
                }
                require(foundStory, "human-produced story video is eligible for auto-publication");
            }

            // 4. Zero-wait "Add" ("single") video production: zero pre-gen CLI calls, instant DialogGenerationPlan
            QFile::remove(spyLogPath);
            const int singleRow = rPane.projectsModel()->addProject(
                sampleImg, QString{}, QStringLiteral("red heels"), QStringLiteral("Evening red heels"));
            const QUuid singleProjId = rPane.projectsModel()->projectId(singleRow);
            writeFile(rPane.projectsModel()->projectDir(singleRow).filePath(QStringLiteral("research_context.json")),
                      QJsonDocument(QJsonObject{
                          {QStringLiteral("schemaVersion"), 1},
                          {QStringLiteral("product"), QJsonObject{{QStringLiteral("title"), QStringLiteral("Crimson Stiletto")}}},
                          {QStringLiteral("reference"), QJsonObject{{QStringLiteral("title"), QStringLiteral("Runway Walk")},
                                                                    {QStringLiteral("notes"), QStringLiteral("slow pan")}}}
                      }).toJson());
            rPane.selectProjectRow(singleRow);

            bool sawInstantPlanWithoutCliCall = false;
            bool sawOptionalAiMotionButton = false;
            QTimer planModalDriver;
            planModalDriver.setInterval(20);
            QObject::connect(&planModalDriver, &QTimer::timeout, [&]() {
                QWidget *modal = QApplication::activeModalWidget();
                if (!modal) return;
                if (auto *optDlg = qobject_cast<DialogGenerationOptions *>(modal))
                {
                    if (auto *rk = optDlg->findChild<QRadioButton *>(QStringLiteral("radioKeep")))
                    {
                        rk->setChecked(true);
                    }
                    optDlg->accept();
                }
                else if (auto *planDlg = qobject_cast<DialogGenerationPlan *>(modal))
                {
                    sawInstantPlanWithoutCliCall = !QFileInfo::exists(spyLogPath);
                    sawOptionalAiMotionButton
                        = (planDlg->findChild<QPushButton *>(QStringLiteral("buttonSuggestMotionPromptsAi")) != nullptr);
                    for (auto *sec : planDlg->findChildren<QGroupBox *>())
                    {
                        if (sec->isCheckable())
                        {
                            const bool wantTestBackend = sec->title().contains(QStringLiteral("Test backend"));
                            sec->setChecked(wantTestBackend);
                            if (wantTestBackend)
                            {
                                if (auto *genSec = dynamic_cast<GenerationPlanSection *>(sec))
                                {
                                    genSec->setGenerationCount(1);
                                }
                            }
                        }
                    }
                    planModalDriver.stop();
                    planDlg->accept();
                }
            });
            planModalDriver.start();
            generator.onCall = {};
            generator.browserFailures = 0;
            generator.rejectionFailures = 0;
            generator.fail = false;
            generator.calls.clear();
            auto *btnGen = rPane.findChild<QPushButton *>(QStringLiteral("buttonGenerate"));
            require(btnGen != nullptr, "buttonGenerate present");
            btnGen->click();
            planModalDriver.stop();
            waitForBatch(rPane);

            require(sawInstantPlanWithoutCliCall,
                    "DialogGenerationPlan opened immediately with ZERO pre-generation hook/hashtag CLI calls");
            require(sawOptionalAiMotionButton,
                    "research-backed project exposes optional 'Suggest motion prompts with AI' button inside DialogGenerationPlan");
            require(!QFileInfo::exists(spyLogPath),
                    "entire 'Add' video generation completed with ZERO pre-publish caption/hashtag CLI calls");
            const auto singleRecords = rVids.recordsForProject(singleProjId);
            require(singleRecords.size() == 1, "single video record created");
            const QString singleCode = singleRecords.first()->shortCode;
            const QDir singleGenDir = rPane.projectsModel()->generationDir(singleRow, singleCode, false);
            require(!QFileInfo::exists(singleGenDir.filePath(QStringLiteral("hook-description.txt"))),
                    "hook-description.txt is NOT pre-generated before publish decision");

            // 5. Manual "Mark published" opens DialogHooks and auto-generates 10 options so user picks one first
            auto *genTree = rPane.findChild<QTreeWidget *>(QStringLiteral("treeViewGenerations"));
            auto *btnPublish = rPane.findChild<QPushButton *>(QStringLiteral("buttonPublish"));
            require(genTree && btnPublish, "treeViewGenerations and buttonPublish present");
            rPane.selectGenerationByShortCode(singleCode);
            require(btnPublish->isEnabled(), "buttonPublish enabled on selected creative");

            // 5a. Cancel DialogHooks -> creative must remain UNPUBLISHED
            QTimer rejectHooksTimer;
            rejectHooksTimer.setInterval(25);
            QObject::connect(&rejectHooksTimer, &QTimer::timeout, [&]() {
                if (auto *hooksDlg = qobject_cast<DialogHooks *>(QApplication::activeModalWidget()))
                {
                    rejectHooksTimer.stop();
                    hooksDlg->reject();
                }
            });
            rejectHooksTimer.start();
            btnPublish->click();
            rejectHooksTimer.stop();
            require(!rVids.isPublished(singleRecords.first()->id),
                    "cancelling DialogHooks leaves uncaptioned creative unpublished");

            // 5b. Click "Mark published" again -> wait for 10 generated options in DialogHooks -> pick & accept!
            int generatedHookCountInDialog = 0;
            QTimer pollHooksTimer;
            pollHooksTimer.setInterval(25);
            QObject::connect(&pollHooksTimer, &QTimer::timeout, [&]() {
                if (auto *hooksDlg = qobject_cast<DialogHooks *>(QApplication::activeModalWidget()))
                {
                    if (hooksDlg->allHooks().size() >= 10)
                    {
                        generatedHookCountInDialog = hooksDlg->allHooks().size();
                        pollHooksTimer.stop();
                        hooksDlg->accept();
                    }
                }
            });
            pollHooksTimer.start();
            btnPublish->click();
            pollHooksTimer.stop();

            require(generatedHookCountInDialog == 10,
                    "Mark published opened DialogHooks and auto-generated 10 hook+description+#hashtag options");
            require(rVids.isPublished(singleRecords.first()->id),
                    "accepting DialogHooks marks creative published");
            QString pickedHook, pickedDesc;
            require(CreativeCaptionService::readHookDescriptionFile(singleGenDir, &pickedHook, &pickedDesc),
                    "hook-description.txt persisted after picking in DialogHooks");
            require(CreativeCaptionService::hasPublishableDescriptionAndHashtags(pickedDesc),
                    "persisted description contains caption and #hashtags");
            require(AbstractSocialAccount::extractShortCode(pickedDesc) == singleCode,
                    "persisted description carries tracking shortCode");

            // 6. Automated publish lazy caption generation via CreativeCaptionService::ensurePublishCaption
            const QDir autoCapDir(regDir.filePath(QStringLiteral("auto_pub_gen_dir")));
            autoCapDir.mkpath(QStringLiteral("."));
            CreativeCaptionService::Context autoCtx;
            autoCtx.shortCode = QStringLiteral("QS-0999");
            autoCtx.keyword = QStringLiteral("red heels");
            autoCtx.productSummary = QStringLiteral("Crimson Stiletto Heels");
            autoCtx.formatLabel = QStringLiteral("video");
            autoCtx.hashtagsModel = &rTags;
            const CreativeCaptionService::SingleCaptionResult lazyRes
                = awaitMedia(CreativeCaptionService::ensurePublishCaption(autoCapDir, autoCtx, &spyCli));
            require(lazyRes.generatedByCli, "CreativeCaptionService lazily generated publish caption via CLI");
            require(CreativeCaptionService::hasPublishableDescriptionAndHashtags(lazyRes.description),
                    "auto-publish lazy caption has description and #hashtags");
            require(lazyRes.combinedCaption.contains(QStringLiteral("qs0999"), Qt::CaseInsensitive),
                    "auto-publish lazy caption embeds qs0999 tracking tag");

            QApplication::processEvents();
            if (!previousWd.isEmpty())
            {
                WorkingDirectoryManager::instance()->open(previousWd);
            }
        }

        checkProjectArchiveAndOrder(root);
        std::cout << "Generation checks passed: counts, persistence, replay, isolation, failure, cancellation, products & storytelling.\n";
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
