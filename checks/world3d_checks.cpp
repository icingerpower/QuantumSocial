#pragma GCC optimize("O1")

#include "AbstractCli.h"
#include "CliGrok.h"
#include "gui/WidgetWorld3dStudio.h"
#include "gui/panes/PanePublishing.h"
#include "model/FavoriteHooks.h"
#include "model/PreferredHashtags.h"
#include "model/TableAccounts.h"
#include "model/TableProjects.h"
#include "model/imagegen/AbstractImageGenerator.h"
#include "model/imagegen/ImageGeneratorGeminiWeb.h"
#include "model/research/ResearchStore.h"
#include "model/videogen/AbstractGenerationMethod.h"
#include "model/videogen/AbstractVideoGenerator.h"
#include "model/videogen/TableGenerationSettings.h"
#include "model/videogen/UpgradeOverlayComposer.h"
#include "model/videogen/VideoClipProcessing.h"
#include "model/videogen/VideoGeneratorGrok.h"
#include "model/videogen/VideoGeneratorRouter.h"
#include "model/videos/TableVideos.h"
#include "model/storytemplates/VideoStoryTemplateStore.h"
#include "model/world3d/Abstract3dRenderer.h"
#include "model/world3d/World3dGenerationMethod.h"
#include "model/world3d/World3dStage.h"
#include "model/world3d/World3dLearningJournal.h"
#include "model/world3d/World3dProductionWorkflow.h"
#include "model/world3d/World3dSchemas.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QDialog>
#include <QTimer>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QCoro/QCoroTimer>
#include <QDateTime>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QListWidget>
#include <QJsonObject>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QThread>
#include <QWheelEvent>

#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>

namespace
{

void requireW3d(bool cond, const std::string &msg)
{
    if (!cond)
    {
        throw std::runtime_error("World3d check failed: " + msg);
    }
}

template <typename T>
T awaitW3d(QCoro::Task<T> task, int timeoutMs = 90000)
{
    bool done = false;
    std::exception_ptr ep;
    T result{};
    auto run = [&]() -> QCoro::Task<void> {
        try
        {
            result = co_await task;
        }
        catch (...)
        {
            ep = std::current_exception();
        }
        done = true;
    };
    auto handle = run();
    QElapsedTimer timer;
    timer.start();
    while (!done && timer.elapsed() < timeoutMs)
    {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        if (!done) QThread::msleep(5);
    }
    if (ep)
    {
        std::rethrow_exception(ep);
    }
    requireW3d(done, "coroutine timed out");
    return result;
}

bool makeSolidTestMp4(const QString &path, double durationSec, const QString &color)
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
    {
        return false;
    }
    QDir{}.mkpath(QFileInfo(path).absolutePath());
    QProcess proc;
    proc.start(ffmpeg, {
        QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-f"), QStringLiteral("lavfi"),
        QStringLiteral("-i"), QStringLiteral("color=c=%1:s=160x288:d=%2:r=15").arg(color).arg(durationSec, 0, 'f', 2),
        QStringLiteral("-c:v"), QStringLiteral("libx264"), QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
        path
    });
    return proc.waitForFinished(15000) && proc.exitCode() == 0 && QFileInfo::exists(path);
}

class Mock3dRenderer final : public World3d::Abstract3dRenderer
{
public:
    mutable QStringList renderedScenes;
    mutable QStringList seenStyles;

    QString name() const override { return QStringLiteral("Mock 3D Renderer"); }
    bool isAvailable(QString *) const override { return true; }
    QString installCommand() const override { return {}; }

    QCoro::Task<RenderResult> renderScene(RenderRequest request) const override
    {
        co_await QCoro::sleepFor(std::chrono::milliseconds(5));
        renderedScenes << request.sceneId;
        seenStyles << request.styleId;

        QDir out(request.outputDir);
        out.mkpath(QStringLiteral("."));
        RenderResult res;
        res.startFramePath = out.absoluteFilePath(QStringLiteral("%1_start_3d.png").arg(request.sceneId));
        res.endFramePath = out.absoluteFilePath(QStringLiteral("%1_end_3d.png").arg(request.sceneId));
        res.videoPath = out.absoluteFilePath(QStringLiteral("%1_3d.mp4").arg(request.sceneId));
        res.durationSec = qMax(1.2, request.durationSec);

        QImage startImg(160, 288, QImage::Format_RGB32);
        startImg.fill(request.styleId == QLatin1String("manga") ? Qt::white : QColor(40, 50, 80));
        requireW3d(startImg.save(res.startFramePath), "save mock start 3d png");
        if (request.staging.value("referenceOnly").toBool())
        {
            res.endFramePath.clear();
            res.videoPath.clear();
            co_return res;
        }
        QImage endImg(160, 288, QImage::Format_RGB32);
        endImg.fill(QColor(80, 60, 90));
        requireW3d(endImg.save(res.endFramePath), "save mock end 3d png");

        requireW3d(makeSolidTestMp4(res.videoPath, res.durationSec, QStringLiteral("navy")),
                   "encode mock 3d mp4");
        co_return res;
    }
};

class MockWorld3dVideoGen final : public AbstractVideoGenerator
{
public:
    MockWorld3dVideoGen(QString id, QString name, int priority, bool startEnd)
        : m_id(std::move(id)), m_name(std::move(name)), m_priority(priority), m_startEnd(startEnd) {}

    mutable int callCount = 0;
    mutable QList<int> seenImageCounts;
    mutable QStringList seenPrompts;

    QString getId() const override { return m_id; }
    QString getName() const override { return m_name; }
    int defaultPriority() const override { return m_priority; }
    Capabilities capabilities() const override
    {
        Capabilities c;
        c.supportsSubjectReferenceImages = true;
        c.supportsStartEndFrames = m_startEnd;
        c.supportsStrictFirstFrameLock = m_startEnd;
        return c;
    }

    QCoro::Task<Result> generate(const QString &prompt,
                                 const QStringList &imagePaths,
                                 const QString &outputDir,
                                 const QVariantMap &) const override
    {
        co_await QCoro::sleepFor(std::chrono::milliseconds(5));
        ++callCount;
        seenImageCounts << int(imagePaths.size());
        seenPrompts << prompt;

        QDir{}.mkpath(outputDir);
        const QString outMp4 = QDir(outputDir).absoluteFilePath(
            QStringLiteral("%1_take_%2.mp4").arg(m_id).arg(callCount));
        requireW3d(makeSolidTestMp4(outMp4, 3.2, m_startEnd ? QStringLiteral("teal") : QStringLiteral("purple")),
                   "encode mock video backend mp4");
        Result res;
        res.videoPath = outMp4;
        res.promptSubmitted = true;
        co_return res;
    }

private:
    QString m_id;
    QString m_name;
    int m_priority;
    bool m_startEnd;
};

class NamedStubCli final : public AbstractCli
{
public:
    NamedStubCli(QString name, QString scriptPath, bool canImg = false)
        : m_name(std::move(name)), m_scriptPath(std::move(scriptPath)), m_canImg(canImg) {}

    QString getName() const override { return m_name; }
    QString getDescription() const override { return m_name; }
    bool canGenSvg() const override { return false; }
    bool canGenImages() const override { return m_canImg; }
    bool canGenVideosFromText() const override { return false; }
    bool canGenVideoFromImages() const override { return false; }
    QString getExecutable() const override { return QStandardPaths::findExecutable(QStringLiteral("python3")); }
    QStringList promptArgs() const override { return {m_scriptPath}; }

private:
    QString m_name;
    QString m_scriptPath;
    bool m_canImg;
};

void checkFilmstripTimes(const QDir &dir)
{
    using namespace World3d;
    WidgetWorld3dStudio studio({}, nullptr, nullptr, dir.absolutePath());
    auto *workflow = studio.findChild<World3dProductionWorkflow *>();
    auto *list = studio.findChild<QListWidget *>("listWorld3dFilmstrip");
    auto *parts = studio.findChild<QComboBox *>("comboWorld3dActivePart");
    auto *save = studio.findChild<QPushButton *>("buttonWorld3dSaveFinal");
    requireW3d(workflow && list && parts && save, "Filmstrip controls available");
    auto *tabs = studio.findChild<QTabWidget *>("tabWidgetWorld3dStudio");
    requireW3d(tabs && tabs->count() == 5 && tabs->tabText(4) == "5. Publishing",
               "Publishing is the fifth studio tab beside Filmstrip");
    int requests = 0;
    const auto connection = QObject::connect(&studio, &WidgetWorld3dStudio::publishingTabOpened,
                                             &studio, [&requests]() { ++requests; });
    tabs->setCurrentIndex(4);
    requireW3d(requests == 1, "Selecting Publishing requests the current project's versions");
    tabs->setCurrentIndex(3);
    auto *savedPage = new QWidget;
    studio.showPublishingContent(savedPage);
    requireW3d(tabs->currentIndex() == 4 && tabs->widget(4)->isAncestorOf(savedPage) && requests == 1,
               "Opening a saved cut keeps the selection and avoids a second refresh");
    QTemporaryDir otherProject;
    requireW3d(otherProject.isValid(), "Temporary second project available");
    studio.setProjectDir(otherProject.path());
    requireW3d(requests == 2, "Switching projects refreshes the open Publishing tab");
    QObject::disconnect(connection);
    tabs->setCurrentIndex(3);
    auto &state = workflow->mutableState();
    state.config.totalParts = 2;
    World3dScene first, pending, last, next;
    first.actualDurationSec = 59.96;
    pending.targetDurationSec = 2.3;
    last.actualDurationSec = 4.1;
    next.partNumber = 2;
    state.scenes = {first, pending, last, next};
    workflow->stateChanged();
    parts->setCurrentIndex(parts->findData(1));
    requireW3d(save->text().endsWith("Part 1"), "Save identifies the selected first part");
    requireW3d(list->count() == 4 && list->item(0)->text().startsWith("[00:00.0] P1")
               && list->item(1)->text().startsWith("[01:00.0] P1")
               && list->item(2)->text().startsWith("[~01:02.3] P1")
               && list->item(3)->text().startsWith("[00:00.0] P2"),
               "Start times round across minutes, mark estimates and reset for each part");
    list->setCurrentRow(2);
    parts->setCurrentIndex(parts->findData(2));
    requireW3d(save->text().endsWith("Part 2"), "Save follows the delivery part");
    parts->setCurrentIndex(parts->findData(0));
    requireW3d(save->text().endsWith("All Parts Combined"), "Save identifies the combined video");
    requireW3d(list->currentRow() == 2 && list->item(3)->text().startsWith("[~01:06.4]"),
               "Combined timeline keeps the selected scene");

    state.openingPrefixSceneCount = 1;
    World3dBeginVariant original, alternative;
    original.scenes = {first};
    alternative.variantIndex = 2;
    alternative.scenes = {last};
    state.beginVariants = {original, alternative};
    state.selectedBeginIndex = 1;
    workflow->stateChanged();
    requireW3d(list->item(0)->text().startsWith("[Replaced]") && list->item(1)->text().startsWith("[00:04.1]"),
               "An alternate opening replaces the original prefix");
    state.beginVariants[1].beginKind = "flash_forward_preview";
    workflow->stateChanged();
    requireW3d(list->item(0)->text().startsWith("[00:04.1]") && list->item(1)->text().startsWith("[01:04.1]"),
               "A flash-forward precedes the original opening");
    state.config.totalParts = 1;
    workflow->stateChanged();
    requireW3d(save->text().endsWith("Full Video"), "Save resets when the part selector is rebuilt");
}

void checkFinishedPreviewCue(const QDir &dir)
{
    using namespace World3d;
    QTemporaryDir files;
    WidgetWorld3dStudio studio({}, nullptr, nullptr, dir.absolutePath());
    auto *workflow = studio.findChild<World3dProductionWorkflow *>();
    auto *button = studio.findChild<QPushButton *>("buttonWorld3dPreviewFinished");
    auto *progress = studio.findChild<QProgressBar *>();
    requireW3d(workflow && button && progress && files.isValid(), "Finished preview controls available");
    auto &state = workflow->mutableState();
    state.config.totalParts = 2;
    state.stage = "ASSEMBLED";
    const auto finish = [&](int part) {
        QFile clip(files.filePath(QStringLiteral("part%1.mp4").arg(part)));
        requireW3d(clip.open(QIODevice::WriteOnly), "Create finished clip placeholder");
        clip.close();
        World3dScene scene;
        scene.partNumber = part;
        scene.state = "APPROVED";
        scene.finalClipPath = clip.fileName();
        state.scenes.append(scene);
        state.partAssembledVideoPaths.insert(part, clip.fileName());
        workflow->stateChanged();
    };
    finish(1);
    auto *pulse = button->findChild<QTimer *>();
    requireW3d(button->isEnabled() && button->text().contains("Watch Part 1") && pulse && pulse->isActive()
               && progress->value() == progress->maximum() && progress->format().contains("Watch Part 1"),
               "A finished part replaces the stale progress message and highlights Watch");
    const auto openPreview = [&](int part) {
        bool selected = false;
        QTimer::singleShot(0, &studio, [&]() {
            auto *dialog = studio.findChild<QDialog *>("dialogWorld3dFinishedPreview");
            auto *choices = studio.findChild<QComboBox *>("comboWorld3dFinishedCut");
            selected = choices && choices->currentText() == QStringLiteral("Part %1").arg(part);
            if (dialog) dialog->reject();
        });
        button->click();
        workflow->stateChanged();
        requireW3d(selected && !pulse->isActive() && button->styleSheet().isEmpty(),
                   "Opening the highlighted part clears the cue across refreshes");
    };
    openPreview(1);
    finish(2);
    requireW3d(pulse->isActive() && button->text().contains("Watch Part 2"), "A new part gets its own cue");
    state.stage = "PAUSED_FLOW";
    workflow->stateChanged();
    requireW3d(!pulse->isActive() && progress->format().contains("Run / Resume"), "Flow pause takes priority");
    state.stage = "ASSEMBLED";
    workflow->stateChanged();
    openPreview(2);
}

void checkFlowPause(const QDir &dir)
{
    using namespace World3d;
    // Like Gemini Web, this worker retains the shared profile after returning an image.
    class ImageWorker final : public AbstractImageGenerator
    {
    public:
        mutable int calls = 0;
        mutable bool running = false;
        QString getId() const override { return "test-shared-profile"; }
        QString getName() const override { return getId(); }
        bool isWorkerRunning() const override { return running; }
        void stopWorker() override { running = false; }
        QCoro::Task<Result> generate(const QString &, const QStringList &refs, int, const QString &,
                                     const QVariantMap &, AbstractCli *,
                                     const std::function<void(const QString &)> &,
                                     const std::function<void(const QString &)> &) const override
        {
            ++calls;
            running = true;
            Result result;
            result.imagePaths << refs.first();
            co_return result;
        }
    };
    static ImageWorker imageWorker;
    static AbstractImageGenerator::Recorder imageReg(&imageWorker);
    imageWorker.calls = 0;
    class NativeProvider final : public AbstractVideoGenerator
    {
    public:
        explicit NativeProvider(const QString &id) : m_id(id) {}
        Result reply;
        mutable int calls = 0;
        mutable int refusalsLeft = 0;
        mutable int audioFailuresLeft = 0;
        bool failOptional = false;
        mutable QStringList prompts;
        mutable QVariantMap lastSettings;
        QString getId() const override { return m_id; }
        QString getName() const override { return m_id; }
        Capabilities capabilities() const override
        {
            Capabilities caps;
            caps.supportsStartEndFrames = m_id == "google-flow-browser";
            return caps;
        }
        QCoro::Task<Result> generate(const QString &prompt, const QStringList &, const QString &dir, const QVariantMap &settings) const override
        {
            requireW3d(!imageWorker.isWorkerRunning(), "Release the image profile before video generation");
            ++calls;
            prompts << prompt;
            lastSettings = settings;
            if (audioFailuresLeft > 0)
            {
                --audioFailuresLeft;
                Result failure;
                failure.failureKind = "audio";
                failure.errorMessage = "Google Flow audio generation failed.";
                failure.promptSubmitted = true;
                failure.retryable = false;
                co_return failure;
            }
            if (failOptional && dir.contains("/extra_"))
            {
                Result unavailable;
                unavailable.quotaExceeded = true;
                co_return unavailable;
            }
            if (refusalsLeft > 0)
            {
                --refusalsLeft;
                Result refused;
                refused.rejected = true;
                refused.errorMessage = "Google Flow refused the prompt (enfreindre nos règles).";
                co_return refused;
            }
            co_return reply;
        }
    private:
        QString m_id;
    };
    NativeProvider flow("google-flow-browser"), grok(VideoGeneratorGrok::GENERATOR_ID);
    MockWorld3dVideoGen other("test-other", "Other", 1, false);
    AbstractVideoGenerator::Recorder flowReg(&flow), otherReg(&other);
    World3dProductionWorkflow::RunContext ctx;
    ctx.enableGeminiWebImageFallback = true;
    ctx.geminiWebImageGeneratorOverride = &imageWorker;
    ctx.policyFallbackVideoGeneratorOverride = &grok;
    ctx.workingDirPath = dir.absolutePath();

    const QString frame = dir.filePath("frame.png");
    const QString noTrack = dir.filePath("no_track.mp4");
    QImage still(144, 256, QImage::Format_RGB32);
    still.fill(Qt::black);
    requireW3d(still.save(frame) && makeSolidTestMp4(noTrack, 2.0, "red"), "Flow test inputs");
    auto withAudio = [&](const QString &file, const QString &source) {
        const QString path = dir.filePath(file);
        QProcess ff;
        ff.start("ffmpeg", {"-y", "-v", "error", "-i", noTrack, "-f", "lavfi", "-i", source,
                            "-t", "2", "-c:v", "copy", "-c:a", "aac", "-threads", "1", path});
        requireW3d(ff.waitForFinished(15000) && ff.exitCode() == 0, "Flow test audio");
        return path;
    };
    const auto silence = withAudio("silence.mp4", "anullsrc=r=48000:cl=mono");
    const auto audible = withAudio("audible.mp4", "sine=frequency=440:sample_rate=48000");
    World3dProductionWorkflow wf;
    wf.setProjectDir(dir.filePath("pause"));
    auto &st = wf.mutableState();
    st.config.idea = "Flow audio pause";
    st.config.videoGeneratorIds = {other.getId()};
    st.config.addSubtitles = false;
    st.config.policyFallbackAfterAttempts = 1;
    st.config.styleId = "realistic";
    st.config.threeDOnly = false;
    World3dCharacter speaker;
    speaker.id = "vera";
    speaker.name = "Vera";
    speaker.voiceId = "af_heart";
    speaker.gender = "female";
    st.characters << speaker;
    World3dScene sc;
    sc.speakerId = speaker.id;
    sc.sceneId = "first";
    sc.clipType = "dialogue";
    sc.dialogueText = "Stop.";
    sc.partNumber = 1;
    sc.state = "3D_READY";
    sc.targetDurationSec = 2;
    sc.startFrame3dPath = sc.endFrame3dPath = sc.styledStartImagePath = sc.styledEndImagePath = frame;
    sc.voiced3dClipPath = noTrack;
    st.scenes << sc;
    sc.sceneId = "next";
    st.scenes << sc;
    for (auto &item : st.scenes) item.renderRevision = renderRevision(st, item);
    st.partPreview3dPaths.insert(1, noTrack);
    st.previewRevisions.insert(1, wf.previewRevision(1));
    requireW3d(wf.approve3dPart(1).ok, "Approve the test preview");
    auto checkPaused = [&](int expectedCalls) {
        const auto res = awaitW3d(wf.runStep7To9StyledVideoAndQa(ctx, -1, 1));
        requireW3d(!res.ok && res.message.contains("Run / Resume") && res.message.contains("first")
                   && flow.calls == expectedCalls && other.callCount == 0,
                   "Pause without fallback or calls for later scenes: " + res.message.toStdString());
        requireW3d(wf.loadManifest() && st.stage == "PAUSED_FLOW" && st.scenes[0].state == "PAUSED_FLOW"
                   && st.scenes[0].finalClipPath.isEmpty() && st.scenes[1].state == "3D_READY"
                   && st.totalTweaksUsed == 0 && wf.check3dApproval(1).ok,
                   "Pause survives reload with 3D approval and retry budget intact");
    };
    checkPaused(0);
    st.config.videoGeneratorIds << flow.getId();
    st.scenes[0].styledEndImagePath.clear();
    flow.reply.quotaExceeded = true;
    flow.reply.retryAfterSec = 300;
    checkPaused(1);
    requireW3d(imageWorker.calls == 1 && QFileInfo::exists(st.scenes[0].styledEndImagePath),
               "Generate and save the optional end frame before launching Flow");
    flow.reply = {};
    // Without Grok fallback configured, Flow uses all X attempts (videoRetryLimit=3) before pausing.
    ctx.policyFallbackVideoGeneratorOverride = nullptr;
    flow.refusalsLeft = 3;
    checkPaused(4);
    requireW3d(imageWorker.calls == 1, "Reuse the end frame on resume");
    // With Grok fallback configured, Phase 1 (Flow) -> Phase 2 (X attempts on Grok) MUST ALWAYS run before pausing!
    st.config.videoRetryLimit = 3;
    st.config.policyFallbackAfterAttempts = 2;
    ctx.policyFallbackVideoGeneratorOverride = &grok;
    grok.reply.videoPath = silence;
    flow.refusalsLeft = 2;
    checkPaused(6);
    requireW3d(grok.calls == 3 && st.scenes[0].lastError.contains("Grok fallback")
               && st.scenes[0].lastError.contains("No speech detected"),
               "After Flow refusals, Grok runs all X (3) attempts before pausing if Grok is silent");
    // Missing/silent Flow audio retries all X (3) Flow attempts AND then all X (3) Grok attempts — never stops early!
    flow.reply.videoPath = noTrack;
    checkPaused(9);
    requireW3d(grok.calls == 6, "Missing Flow audio tries all 3 Flow attempts then all 3 Grok attempts");
    flow.reply.videoPath = silence;
    checkPaused(12);
    requireW3d(grok.calls == 9, "Silent Flow audio tries all 3 Flow attempts then all 3 Grok attempts");
    // Mixed failures (2 Flow audio failures + 1 Flow refusal, like begin2_s01!) MUST still run Grok and succeed!
    flow.reply = {};
    flow.reply.videoPath = audible;
    flow.audioFailuresLeft = 2;
    flow.refusalsLeft = 1;
    grok.reply.videoPath = audible;
    const auto mixedRecovered = awaitW3d(wf.runStep7To9StyledVideoAndQa(ctx, -1, 1), 180000);
    requireW3d(mixedRecovered.ok && flow.calls == 16 && grok.calls == 10
               && st.scenes[0].usedVideoGeneratorId == grok.getId()
               && st.scenes[1].usedVideoGeneratorId == flow.getId()
               && st.scenes[0].state == "APPROVED",
               "Mixed Flow audio failures + refusal proceeds to Grok fallback and approves scene");
    // Reset scene 0 & scene 1 cleanly for the QA warning-take scoring check below.
    st.scenes[0].state = QStringLiteral("3D_READY");
    st.scenes[0].finalClipPath.clear();
    st.scenes[0].usedVideoGeneratorId.clear();
    st.scenes[1].state = QStringLiteral("3D_READY");
    st.scenes[1].finalClipPath.clear();
    st.scenes[1].usedVideoGeneratorId.clear();
    st.stage = QStringLiteral("RENDER_3D");
    const int baseFlowCalls = flow.calls;
    const int baseGrokCalls = grok.calls;

    // Rate each generated take independently, including less successful later takes.
    const QString qaScript = dir.filePath("visual_review.py");
    QFile qaFile(qaScript);
    requireW3d(qaFile.open(QIODevice::WriteOnly), "Create visual QA test reviewer");
    qaFile.write(R"PY(import json, pathlib, sys
prompt = sys.stdin.read()
if "TIER 3 (SCENE REPAIR)" in prompt:
    if "Scene: presentation " in prompt:
        assert "Give up this chair." in prompt and "humiliation" in prompt
        print(json.dumps({"summary":"Reframe the order","cameraShot":"steady wider two-shot",
                          "presentationOnly":True,"visualDescription":"A wider angle on the original exchange.",
                          "stylePromptNotes":"Keep the chair visible","videoPrompt":"Emphasize Vera's expression"}))
    else:
        print(json.dumps({"summary":"Different interaction","presentationOnly":True,
                          "actionSummary":"Lily hands the signed form to Vera."}))
    sys.exit(0)
assert "PASS|WARN|TRIM_END|RETRY" in prompt
assert "story-critical prop" in prompt
assert "visualScore" in prompt
counter = pathlib.Path("count")
i = int(counter.read_text()) if counter.exists() else 0
counter.write_text(str(i + 1))
if "scene 'presentation'" in prompt or "scene 'material'" in prompt:
    assert "incidentalGestureOnly" in prompt
    print(json.dumps({"verdict":"RETRY","category":"missing_action","incidentalGestureOnly":i == 1,
                      "reason":"The form already rests on the table" if i else "The confrontation is missing"}))
elif pathlib.Path("major").exists():
    print(json.dumps({"verdict":"RETRY","reason":"Missing lead and wrong amount on the form"}))
elif "scene 'next'" in prompt and i == 1:
    print(json.dumps({"verdict":"PASS","visualScore":10,"reason":"Clean second take"}))
else:
    print(json.dumps({"verdict":"WARN","visualScore":[6,9,7][min(i,2)],"reason":f"Extra pen in take {i+1}"}))
)PY");
    qaFile.close();
    NamedStubCli reviewer("Offline visual QA", qaScript);
    ctx.qaCli = &reviewer;

    // Grok should keep take 2 of 3. Flow should stop at the first clean pass.
    requireW3d(World3dConfig::fromJson({}).extraWarningTakes == 1, "One optional take by default");
    st.config.extraWarningTakes = 2;
    st.flowProjectUrl = "https://flow.google.com/project/test";
    flow.refusalsLeft = 2;
    flow.reply.videoPath = audible;
    grok.reply.videoPath = audible;
    const auto resumed = awaitW3d(wf.runStep7To9StyledVideoAndQa(ctx, -1, 0), 360000);
    requireW3d(resumed.ok && flow.calls == baseFlowCalls + 4 && grok.calls == baseGrokCalls + 3 && other.callCount == 0 && st.stage == "ASSEMBLED"
               && st.scenes[0].usedVideoGeneratorId == grok.getId() && st.scenes[1].usedVideoGeneratorId == flow.getId()
               && st.totalTweaksUsed == 0 && wf.check3dApproval(1).ok,
               "Resume with native Grok audio and return to Flow: " + resumed.message.toStdString());
    requireW3d(grok.prompts.last() == flow.prompts.at(baseFlowCalls + 1)
               && grok.prompts.last().contains(buildLockedVoiceProfile(speaker))
               && grok.prompts.last().contains("Stop.") && !grok.lastSettings.contains("conversationUrl")
               && flow.lastSettings.value("conversationUrl").toString() == st.flowProjectUrl
               && flow.lastSettings.value("inPageRejectionRetries", -1).toInt() == 0,
               "Share the same speaker profile and line without sharing Flow session settings");
    requireW3d(awaitW3d(VideoClipProcessing::probeMetadata(st.scenes[0].finalClipPath)).hasAudio,
               "Preserve native fallback audio without a synthetic voice file");
    requireW3d(wf.loadManifest() && st.config.extraWarningTakes == 2
               && st.scenes[0].qaVerdict == "WARN" && st.scenes[1].qaVerdict == "PASS"
               && st.scenes[0].qaNotes == "Extra pen in take 2" && st.scenes[1].qaNotes == "Clean second take"
               && st.scenes[0].finalClipPath.contains("/extra_") && QFileInfo::exists(st.scenes[0].finalClipPath)
               && st.scenes[0].state == "APPROVED" && st.scenes[1].state == "APPROVED",
               "Keep the highest-scoring warning and stop early on a clean take");

    st.config.sourceStoryTemplateId = "subtitle-dna";
    st.config.enableFlashForwardBegins = true;
    st.openingPrefixSceneCount = 1;
    World3dBeginVariant original, alternate;
    original.scenes << st.scenes.first();
    alternate.variantIndex = 2;
    alternate.beginKind = "flash_forward_preview";
    alternate.preview3dPath = noTrack;
    sc.sceneId = "alternate";
    sc.renderRevision = renderRevision(st, sc);
    alternate.scenes << sc;
    st.beginVariants << original << alternate;
    st.previewRevisions.insert(1, wf.previewRevision(1));
    requireW3d(wf.approve3dPart(1).ok, "Approve Story DNA openings");
    const int beforeAltFlow = flow.calls;
    const int beforeAltGrok = grok.calls;
    ctx.policyFallbackVideoGeneratorOverride = nullptr; // Without Grok configured, Flow offline pauses after Flow attempts
    flow.reply = {};
    flow.reply.retryable = false;
    flow.reply.errorMessage = "Flow is offline";
    const auto alt = awaitW3d(wf.runStep7To9StyledVideoAndQa(ctx, -1, 1));
    requireW3d(!alt.ok && alt.message.contains("alternate") && wf.loadManifest()
               && st.beginVariants[1].scenes[0].state == "PAUSED_FLOW" && wf.check3dApproval(1).ok
               && !wf.isPartComplete(1) && flow.calls == beforeAltFlow + 3 && grok.calls == beforeAltGrok && other.callCount == 0,
               "Story DNA opening failure keeps Run / Resume available despite a previous export");
    ctx.policyFallbackVideoGeneratorOverride = &grok;
    const QDir altQa(dir.filePath("pause/world3d/frames/qa_alternate"));
    QFile major(altQa.filePath("major"));
    requireW3d(altQa.mkpath(".") && major.open(QIODevice::WriteOnly), "Set major visual issue");
    major.close();
    flow.refusalsLeft = 2;
    const auto rejected = awaitW3d(wf.runStep7To9BeginVariantsOnly(ctx));
    requireW3d(!rejected.ok && rejected.message.contains("visual QA requested a retry")
               && st.beginVariants[1].scenes[0].qaVerdict == "RETRY"
               && st.beginVariants[1].scenes[0].state == "PAUSED_FLOW"
               && st.beginVariants[1].scenes[0].finalClipPath.isEmpty()
               && grok.calls == beforeAltGrok + 3,
               "A story-changing defect blocks the fallback clip after trying all X Grok attempts");
    requireW3d(major.remove(), "Clear major visual issue");
    st.config.extraWarningTakes = 0;
    const int beforeRetryFlow = flow.calls;
    const int beforeRetryGrok = grok.calls;
    flow.refusalsLeft = 2;
    const auto retry = awaitW3d(wf.runStep7To9BeginVariantsOnly(ctx));
    requireW3d(retry.ok && flow.calls == beforeRetryFlow + 2 && grok.calls == beforeRetryGrok + 1 && other.callCount == 0
               && st.beginVariants[1].scenes[0].usedVideoGeneratorId == grok.getId()
               && st.beginVariants[1].scenes[0].qaVerdict == "WARN"
               && st.beginVariants[1].scenes[0].state == "APPROVED",
               "Retry only the unfinished Story DNA opening: " + retry.message.toStdString());

    st.config.extraWarningTakes = 1;
    st.beginVariants[1].assembledPath.clear();
    st.beginVariants[1].scenes[0] = sc;
    const int beforeUnavailFlow = flow.calls;
    const int beforeUnavailGrok = grok.calls;
    flow.reply = {};
    flow.reply.videoPath = audible;
    flow.failOptional = true;
    const auto unavailable = awaitW3d(wf.runStep7To9BeginVariantsOnly(ctx), 180000);
    requireW3d(unavailable.ok && flow.calls == beforeUnavailFlow + 2 && grok.calls == beforeUnavailGrok && wf.loadManifest()
               && st.beginVariants[1].scenes[0].qaVerdict == "WARN"
               && st.beginVariants[1].scenes[0].state == "APPROVED"
               && QFileInfo::exists(st.beginVariants[1].scenes[0].finalClipPath),
               "An optional quota failure preserves the usable first take and never escalates");

    TableGenerationSettings uiSettings(dir.absolutePath());
    ResearchStore uiStore(dir.absolutePath());
    WidgetWorld3dStudio studio({}, &uiSettings, &uiStore, dir.absolutePath());
    studio.setProjectDir(wf.projectDir());
    auto *studioWorkflow = studio.findChild<World3dProductionWorkflow *>();
    auto *log = studio.findChild<QPlainTextEdit *>("plainTextWorld3dLog");
    requireW3d(studioWorkflow && log, "Studio workflow and log are available");
    const QString stampFormat = "[yyyy-MM-dd HH:mm:ss] ";
    const QString before = QDateTime::currentDateTime().toString(stampFormat);
    const QString message = "Paused at hook_03.";
    studioWorkflow->logMessage(message);
    const QString after = QDateTime::currentDateTime().toString(stampFormat);
    const QString lastLine = log->toPlainText().section('\n', -1);
    requireW3d(lastLine == before + message || lastLine == after + message,
               "Studio logs include the local date and time down to seconds");
    auto *extras = studio.findChild<QSpinBox *>("spinWorld3dExtraWarningTakes");
    auto *filmstrip = studio.findChild<QListWidget *>("listWorld3dFilmstrip");
    requireW3d(extras && extras->value() == 1 && filmstrip && filmstrip->count() == 2
               && filmstrip->item(0)->text().contains("QA warning")
               && filmstrip->item(0)->toolTip().contains("Extra pen in take 2"),
               "Studio displays the selected warning after a reload");
    extras->setValue(0);
    studio.saveManifestNow();
    requireW3d(wf.loadManifest() && st.config.extraWarningTakes == 0, "Persist zero extra takes from Setup");

    // A confirmed audio failure is distinct from a policy refusal or an unknown purchase.
    {
        World3dProductionWorkflow audio;
        audio.setProjectDir(dir.filePath("audio_retry"));
        auto &state = audio.mutableState();
        state.config.videoGeneratorIds = {flow.getId()};
        state.config.videoRetryLimit = 3;
        state.config.extraWarningTakes = 0;
        state.config.addSubtitles = false;
        state.characters << speaker;
        state.scenes << sc;
        auto &shot = state.scenes.first();
        shot.sceneId = "scene_006";
        shot.dialogueText = "She paid in full. My jeans don't change that.";
        shot.cameraShot = "Close-up";
        shot.renderRevision = renderRevision(state, shot);
        state.partPreview3dPaths.insert(1, noTrack);
        state.previewRevisions.insert(1, audio.previewRevision(1));
        requireW3d(audio.approve3dPart(1).ok, "Approve the audio test shot");
        const int beforeFlow = flow.calls;
        const int beforeGrok = grok.calls;
        ctx.policyFallbackVideoGeneratorOverride = nullptr; // Test pure Flow audio retries first without Grok
        flow.audioFailuresLeft = 3;
        const auto exhausted = awaitW3d(audio.runStep7To9StyledVideoAndQa(ctx, -1, 1));
        requireW3d(!exhausted.ok && flow.calls == beforeFlow + 3
                   && flow.lastSettings.value("returnAudioFailures").toBool()
                   && flow.prompts.at(beforeFlow + 1).contains("No music, sound effects")
                   && flow.prompts.last().contains(shot.dialogueText)
                   && flow.prompts.last().contains(buildLockedVoiceProfile(speaker))
                   && flow.prompts.last() != flow.prompts.at(beforeFlow + 1)
                   && audio.loadManifest() && audio.check3dApproval(1).ok && state.totalTweaksUsed == 0,
                   "Retry confirmed audio failures within the budget without changing the line or voice");
        flow.reply = {};
        flow.reply.failureKind = "submission_uncertain";
        flow.reply.promptSubmitted = true;
        flow.reply.errorMessage = "Unconfirmed submission";
        const auto uncertain = awaitW3d(audio.runStep7To9StyledVideoAndQa(ctx, -1, 1));
        requireW3d(!uncertain.ok && flow.calls == beforeFlow + 4 && uncertain.message.contains("Unconfirmed"),
                   "An unconfirmed submission never triggers an automatic Flow double-spend retry");
        state.scenes.first().currentPromptAttempts = 1;
        state.scenes.first().lastError = "Paused at scene_006. Google Flow audio generation failed. Use Run / Resume";
        flow.reply = {};
        flow.reply.videoPath = audible;
        flow.audioFailuresLeft = 1;
        const auto recovered = awaitW3d(audio.runStep7To9StyledVideoAndQa(ctx, -1, 1), 180000);
        requireW3d(recovered.ok && flow.calls == beforeFlow + 6 && grok.calls == beforeGrok
                   && flow.prompts.at(beforeFlow + 4).contains("No music, sound effects")
                   && audio.loadManifest() && state.scenes.first().currentPromptAttempts == 3
                   && state.scenes.first().state == "APPROVED" && audio.check3dApproval(1).ok,
                   "Resume a saved first-attempt audio failure and recover on the final Flow attempt");
        // Now verify: with Grok enabled, 3 Flow audio failures automatically continue into Grok (up to 3 attempts) and recover!
        ctx.policyFallbackVideoGeneratorOverride = &grok;
        state.scenes.first().state = QStringLiteral("3D_READY");
        state.scenes.first().finalClipPath.clear();
        state.scenes.first().usedVideoGeneratorId.clear();
        state.stage = QStringLiteral("RENDER_3D");
        const int beforeAudioGrokFlow = flow.calls;
        const int beforeAudioGrokCalls = grok.calls;
        flow.reply = {};
        flow.audioFailuresLeft = 3;
        grok.reply.videoPath = audible;
        const auto grokAudioRecovered = awaitW3d(audio.runStep7To9StyledVideoAndQa(ctx, -1, 1), 180000);
        requireW3d(grokAudioRecovered.ok && flow.calls == beforeAudioGrokFlow + 3
                   && grok.calls == beforeAudioGrokCalls + 1
                   && state.scenes.first().usedVideoGeneratorId == grok.getId()
                   && state.scenes.first().state == "APPROVED",
                   "3 Flow audio failures automatically fall back to Grok and recover without pausing");
    }

    // Reach Tier 3 with a single rejection. Never launch the live renderer or a voice service.
    Mock3dRenderer renderer;
    Abstract3dRenderer::ScopedOverride rendererGuard(&renderer);
    ctx.policyFallbackVideoGeneratorOverride = nullptr;
    flow.failOptional = false;
    flow.reply = {};
    flow.reply.videoPath = audible;
    for (bool material : {false, true})
    {
        World3dProductionWorkflow repair;
        sc.sceneId = material ? "material" : "presentation";
        sc.cameraShot = "medium shot";
        sc.actionSummary = "Vera puts the form on the table.";
        sc.emotionalBeat = "humiliation";
        sc.escalationTier = 2;
        sc.dialogueText = material ? "" : "Give up this chair.";
        sc.speakerId = material ? "" : speaker.id;
        sc.clipType = material ? "other_action" : "dialogue";
        repair.setProjectDir(dir.filePath(sc.sceneId));
        auto &state = repair.mutableState();
        state.config.videoGeneratorIds = {flow.getId()};
        state.config.videoRetryLimit = 1;
        state.config.totalRetryAfterTweakLimit = 1;
        state.config.extraWarningTakes = 0;
        state.config.addSubtitles = false;
        state.characters << speaker;
        state.scenes << sc;
        state.scenes.first().renderRevision = renderRevision(state, state.scenes.first());
        state.partPreview3dPaths.insert(1, noTrack);
        const QString approved = repair.previewRevision(1);
        state.previewRevisions.insert(1, approved);
        requireW3d(repair.approve3dPart(1).ok, "Approve the original shot");
        const int beforeCalls = flow.calls;
        const auto result = awaitW3d(repair.runStep7To9StyledVideoAndQa(ctx, -1, 1), 180000);
        requireW3d(repair.loadManifest() && state.totalTweaksUsed == 1, "Tier 3 repair persisted");
        const auto &shot = state.scenes.first();
        if (material)
        {
            requireW3d(!result.ok && !repair.check3dApproval(1).ok && flow.calls == beforeCalls + 1
                       && renderer.renderedScenes == QStringList{"material"} && shot.state == "3D_READY"
                       && shot.actionSummary.contains("signed form"),
                       "A changed interaction must stop for review before another generation");
        }
        else
        {
            requireW3d(result.ok && repair.check3dApproval(1).ok && state.approved3dRevisions.value(1) == approved
                       && renderer.renderedScenes.isEmpty() && flow.calls == beforeCalls + 2
                       && shot.cameraShot == sc.cameraShot && shot.actionSummary == sc.actionSummary
                       && shot.visualDescription == sc.visualDescription
                       && shot.dialogueText == sc.dialogueText && shot.stylePromptNotes.contains("steady wider two-shot")
                       && shot.state == "APPROVED" && shot.qaVerdict == "WARN",
                       "Camera repair preserves approval and a minor gesture becomes a warning: " + result.message.toStdString());
        }
    }
    std::cout << "Flow and Grok pause, resume, warning selection, opening and Tier 3 checks passed." << std::endl;
}

} // namespace

void checkWorld3dWorkflow(const QDir &root)
{
    const QDir workDir(root.absoluteFilePath(QStringLiteral("world3d_checks")));
    workDir.mkpath(QStringLiteral("."));

    checkFilmstripTimes(workDir);
    checkFinishedPreviewCue(workDir);
    checkFlowPause(workDir);
    if (qEnvironmentVariableIsSet("QS_FLOW_AUDIO_ONLY")) return;

    // 1. Verify exact 6 Social Needs & 8 Narrative Mechanisms from Storytelling_Theory_Study_Sheet.pdf
    const auto &needs = World3d::socialNeeds();
    requireW3d(needs.size() == 6, "expected exactly 6 PDF social needs");
    for (const auto &n : needs)
    {
        requireW3d(!n.label.isEmpty() && !n.underlyingFear.isEmpty()
                   && !n.emotionalArc.isEmpty() && !n.reward.isEmpty()
                   && !n.toolTip.isEmpty(),
                   "every social need must have fear, arc, reward, and tooltip");
    }

    const auto &mechs = World3d::narrativeMechanisms();
    requireW3d(mechs.size() == 8, "expected exactly 8 PDF narrative mechanisms");
    for (const auto &m : mechs)
    {
        requireW3d(!m.label.isEmpty() && !m.drivesEngagement.isEmpty()
                   && !m.primaryNeeds.isEmpty() && !m.toolTip.isEmpty(),
                   "every narrative mechanism must have engagement, primary needs, and tooltip");
    }

    requireW3d(World3d::styles().size() >= 3, "styles catalog has realistic, manga, cartoon");

    // 2. Verify validators: mandatory idea, >=5 min duration, 100% proportions, simple-action guard
    {
        World3d::World3dConfig cfg;
        requireW3d(!World3d::validateConfig(cfg).isEmpty(), "empty idea must be rejected");
        cfg.idea = QStringLiteral("An overlooked tailor reveals her hidden label.");
        cfg.videoGeneratorIds = {QStringLiteral("g1")};
        requireW3d(World3d::validateConfig(cfg).isEmpty(), "valid default config passes");
        cfg.targetDurationSec = 180;
        requireW3d(!World3d::validateConfig(cfg).isEmpty(), "< 5 min duration must be rejected");
        cfg.targetDurationSec = 300;
        cfg.dialoguePct += 5; // sum = 105
        requireW3d(!World3d::validateConfig(cfg).isEmpty(), "proportions != 100% must be rejected");

        requireW3d(!World3d::validateSimpleAction(QStringLiteral("Epic lightsaber duel in the hallway")).isEmpty(),
                   "lightsaber duel must be rejected");
        requireW3d(!World3d::validateSimpleAction(QStringLiteral("Intense MMA fight on stage")).isEmpty(),
                   "MMA fight must be rejected");
        requireW3d(World3d::validateSimpleAction(QStringLiteral("Heroine turns calmly and places the box on the table")).isEmpty(),
                   "simple grounded action must pass");
    }

    // 3. Verify unique locked Kokoro voices per character
    {
        QList<World3d::World3dCharacter> cast;
        World3d::World3dCharacter c1; c1.id = QStringLiteral("claire"); c1.gender = QStringLiteral("female");
        World3d::World3dCharacter c2; c2.id = QStringLiteral("diane"); c2.gender = QStringLiteral("female");
        World3d::World3dCharacter c3; c3.id = QStringLiteral("victor"); c3.gender = QStringLiteral("male");
        cast << c1 << c2 << c3;
        World3d::assignLockedCharacterVoices(cast);
        requireW3d(!cast[0].voiceId.isEmpty() && !cast[1].voiceId.isEmpty() && !cast[2].voiceId.isEmpty(),
                   "every character receives a locked Kokoro voice");
        requireW3d(cast[0].voiceId != cast[1].voiceId && cast[0].voiceId != cast[2].voiceId,
                   "characters receive distinct locked Kokoro voice IDs");
    }

    // 4. Verify UpgradeOverlayComposer websiteDomain ("pradize.com") serialization & rendering
    {
        UpgradeOverlayComposer::UpgradeOverlaySpec spec;
        spec.enabled = true;
        spec.brandName = QStringLiteral("PRADIZE");
        spec.websiteDomain = QStringLiteral("pradize.com");
        spec.productName = QStringLiteral("Savina");
        spec.productType = QStringLiteral("Heels");
        const auto rt = UpgradeOverlayComposer::UpgradeOverlaySpec::fromJson(spec.toJson());
        requireW3d(rt.websiteDomain == QStringLiteral("pradize.com"), "websiteDomain JSON roundtrip");
        const QImage card = UpgradeOverlayComposer::renderCardLayer(rt, 720, 1280);
        requireW3d(!card.isNull() && card.width() == 720 && card.height() == 1280, "pradize.com upgrade card rendered");
    }

    // 5. Verify WidgetWorld3dStudio defaults & smart CLI matching (Astra High + Gemini Neon XHigh)
    const QString mockCliScript = workDir.absoluteFilePath(QStringLiteral("mock_world3d_cli.py"));
    const QString stateFile = workDir.absoluteFilePath(QStringLiteral("mock_cli_counters.json"));
    QFile::remove(stateFile);
    {
        QFile f(mockCliScript);
        requireW3d(f.open(QIODevice::WriteOnly), "write mock_world3d_cli.py");
        const QByteArray pySrc =
            "import json, os, re, shutil, sys\n"
            "prompt = sys.stdin.read()\n"
            "state_path = " + QJsonDocument(QJsonArray{stateFile}).toJson(QJsonDocument::Compact).mid(1).chopped(1) + "\n"
            "st = json.load(open(state_path)) if os.path.exists(state_path) else {}\n"
            "def save(): json.dump(st, open(state_path, 'w'))\n"
            "if 'RASTER_IMAGE_GENERATION' in prompt:\n"
            "    m = re.search(r\"as exactly '([^']+\\.png)'\", prompt)\n"
            "    if m:\n"
            "        dst = os.path.join(os.getcwd(), m.group(1))\n"
            "        ref = re.search(r\"reference frame '([^']+\\.png)'\", prompt)\n"
            "        if ref and os.path.exists(os.path.join(os.getcwd(), ref.group(1))):\n"
            "            shutil.copyfile(os.path.join(os.getcwd(), ref.group(1)), dst)\n"
            "        else:\n"
            "            import base64\n"
            "            png_1x1 = base64.b64decode('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==')\n"
            "            open(dst, 'wb').write(png_1x1)\n"
            "        print(m.group(1))\n"
            "elif 'STEP 1' in prompt:\n"
            "    print(json.dumps({'title': 'Silent Atelier', 'hook': 'They laughed at her shoes until the gala.',\n"
            "                      'description': 'Underestimated designer comeback #pradize #drama',\n"
            "                      'script': 'CLAIRE: \"You told everyone my work belonged in the basement.\"\\nVICTOR: \"And tonight you will prove us right.\"'}))\n"
            "elif 'script doctor' in prompt:\n"
            "    c = st.get('script_rev', 0) + 1; st['script_rev'] = c; save()\n"
            "    if c == 1:\n"
            "        print(json.dumps({'done': False, 'summary': 'Sharpened emotional hook', 'critique': 'Raise tension',\n"
            "                          'improvedScript': 'CLAIRE: \"You stole my sketch and mocked my shoes.\"\\nVICTOR: \"Nobody here believes you.\"'}))\n"
            "    else:\n"
            "        print(json.dumps({'done': True, 'summary': 'Peak emotional tension reached', 'critique': '', 'improvedScript': ''}))\n"
            "elif 'Convert the script below into a COMPLETE production specification' in prompt:\n"
            "    print(json.dumps({\n"
            "        'characters': [\n"
            "            {'id': 'claire', 'name': 'Claire', 'role': 'heroine', 'gender': 'female', 'ageGroup': 'adult', 'appearance': 'Dark bob hair', 'baseOutfit': 'Plain coat'},\n"
            "            {'id': 'victor', 'name': 'Victor', 'role': 'antagonist', 'gender': 'male', 'ageGroup': 'adult', 'appearance': 'Sharp suit', 'baseOutfit': 'Navy blazer'}\n"
            "        ],\n"
            "        'locations': [{'id': 'gala', 'name': 'Gala Hall', 'description': 'Marble hall', 'lightingMood': 'warm'}],\n"
            "        'scenes': [\n"
            "            {'sceneId': 'scene_01', 'clipType': 'dialogue', 'targetDurationSec': 3.5, 'locationId': 'gala',\n"
            "             'characterIds': ['claire', 'victor'], 'hasPeople': True, 'speakerId': 'claire', 'listenerId': 'victor',\n"
            "             'dialogueText': 'You mocked my name in front of the entire board.', 'mood': 'tension',\n"
            "             'cameraShot': 'medium close-up', 'actionSummary': 'Claire speaks calmly while holding an invitation',\n"
            "             'visualDescription': 'Claire faces Victor across marble table', 'heroineOutfitChangesHere': True, 'outfitStateAfter': 'Crimson heels and tailored dress'},\n"
            "            {'sceneId': 'scene_02', 'clipType': 'dialogue', 'targetDurationSec': 3.5, 'locationId': 'gala',\n"
            "             'characterIds': ['victor', 'claire'], 'hasPeople': True, 'speakerId': 'victor', 'listenerId': 'claire',\n"
            "             'dialogueText': 'Nobody in this hall knows who you are.', 'mood': 'humiliation',\n"
            "             'cameraShot': 'over-shoulder medium', 'actionSummary': 'Victor smirks and adjusts his cufflink',\n"
            "             'visualDescription': 'Victor looks down dismissively'},\n"
            "            {'sceneId': 'scene_03', 'clipType': 'silent_emotion', 'targetDurationSec': 3.5, 'locationId': 'gala',\n"
            "             'characterIds': ['claire'], 'hasPeople': True, 'speakerId': '', 'listenerId': '',\n"
            "             'dialogueText': '', 'mood': 'resolve',\n"
            "             'cameraShot': 'slow push-in close-up', 'actionSummary': 'Claire steadies her breath and lifts her chin',\n"
            "             'visualDescription': 'Quiet resolve flashes in Claire eyes'},\n"
            "            {'sceneId': 'scene_04', 'clipType': 'env_product', 'targetDurationSec': 2.0, 'locationId': 'gala',\n"
            "             'characterIds': [], 'hasPeople': False, 'speakerId': '', 'listenerId': '',\n"
            "             'dialogueText': '', 'mood': 'triumph',\n"
            "             'cameraShot': 'low detail shot', 'actionSummary': 'Marble floor spotlight reflects polished heels',\n"
            "             'visualDescription': 'Editorial detail of boutique entrance'}\n"
            "        ]\n"
            "    }))\n"
            "elif 'Review and refine this 3D scene breakdown' in prompt:\n"
            "    print(json.dumps({'done': True, 'summary': 'Scene breakdown clean and grounded', 'critique': ''}))\n"
            "elif 'adding Fashion Upgrade scenes' in prompt:\n"
            "    print(json.dumps({'upgrades': [{'afterSceneId': 'scene_01', 'productName': 'Savina', 'productType': 'Heels',\n"
            "                                    'cameraShot': 'low-angle shoe reveal', 'visualDescription': 'Pradize.com Savina heels upgrade reveal'}]}))\n"
            "elif '3D staging & lighting specification' in prompt:\n"
            "    print(json.dumps({'worldPalette': 'warm champagne', 'lightingStyle': 'cinematic 3-point', 'cameraStyle': 'steady dolly'}))\n"
            "elif 'extract EVERY character and EVERY location' in prompt:\n"
            "    print(json.dumps({\n"
            "        'characters': [{'id': 'mara', 'name': 'Mara', 'role': 'heroine', 'gender': 'female', 'ageGroup': 'adult', 'appearance': 'Dark bob', 'baseOutfit': 'Suit'}],\n"
            "        'locations': [{'id': 'court', 'name': 'Courtroom', 'description': 'Wood courtroom', 'lightingMood': 'dramatic'}]\n"
            "    }))\n"
            "elif 'Convert ONLY Script Block' in prompt:\n"
            "    print(json.dumps({'scenes': [\n"
            "        {'clipType': 'dialogue', 'targetDurationSec': 4.0, 'locationId': 'court', 'characterIds': ['mara'], 'hasPeople': True,\n"
            "         'speakerId': 'mara', 'listenerId': '', 'dialogueText': 'Check page ninety-two.', 'mood': 'tension',\n"
            "         'cameraShot': 'medium close-up', 'actionSummary': 'Mara places the binder on the desk', 'visualDescription': 'Courtroom beat'}\n"
            "    ]}))\n"
            "elif 'FIRST-5-SECONDS HOOK DOCTOR' in prompt:\n"
            "    if 'empty establishing' in prompt.lower() or 'has no people' in prompt.lower() or 'long (> 3.5s)' in prompt.lower():\n"
            "        print(json.dumps({'changed': True, 'summary': 'Replaced slow opening with snappy 2-shot confrontation hook',\n"
            "                          'scenes': [\n"
            "                              {'clipType': 'dialogue', 'targetDurationSec': 2.4, 'locationId': 'gala', 'characterIds': ['claire', 'victor'], 'hasPeople': True,\n"
            "                               'speakerId': 'claire', 'listenerId': 'victor', 'dialogueText': 'You stole my name on live television.',\n"
            "                               'mood': 'tension', 'cameraShot': 'tight dramatic close-up', 'actionSummary': 'Claire locks eyes with Victor calmly',\n"
            "                               'visualDescription': 'Tight confrontation close-up in Gala Hall'},\n"
            "                              {'clipType': 'silent_emotion', 'targetDurationSec': 2.4, 'locationId': 'gala', 'characterIds': ['victor'], 'hasPeople': True,\n"
            "                               'speakerId': '', 'listenerId': '', 'dialogueText': '', 'mood': 'humiliation',\n"
            "                               'cameraShot': 'quick push-in reaction close-up', 'actionSummary': 'Victor freezes in stunned silence',\n"
            "                               'visualDescription': 'Victor stunned reaction in Gala Hall'},\n"
            "                              {'clipType': 'dialogue', 'targetDurationSec': 3.2, 'locationId': 'gala', 'characterIds': ['claire', 'victor'], 'hasPeople': True,\n"
            "                               'speakerId': 'claire', 'listenerId': 'victor', 'dialogueText': 'Wait until they see page ninety-two.',\n"
            "                               'mood': 'resolve', 'cameraShot': 'medium close-up', 'actionSummary': 'Claire raises a sealed folder',\n"
            "                               'visualDescription': 'Claire holds folder calmly in Gala Hall'},\n"
            "                              {'clipType': 'silent_emotion', 'targetDurationSec': 3.0, 'locationId': 'gala', 'characterIds': ['victor'], 'hasPeople': True,\n"
            "                               'speakerId': '', 'listenerId': '', 'dialogueText': '', 'mood': 'tension',\n"
            "                               'cameraShot': 'tight eyes close-up', 'actionSummary': 'Victor swallows nervously',\n"
            "                               'visualDescription': 'Tension spikes in Gala Hall'}\n"
            "                          ]}))\n"
            "    else:\n"
            "        print(json.dumps({'changed': False, 'summary': 'First 5 seconds already snappy and intense', 'scenes': []}))\n"
            "elif 'REVIEW ALTERNATE OPENING FIRST 5 SECONDS' in prompt:\n"
            "    print(json.dumps({'done': True, 'summary': 'Alternate opening first 5s verified sharp and distinct', 'scenes': []}))\n"
            "elif 'ALTERNATE OPENING VERSION' in prompt:\n"
            "    print(json.dumps({\n"
            "        'label': 'Begin Alt (Cold Confrontation)',\n"
            "        'hookAngle': 'Starts directly on sharp accusation with low push-in',\n"
            "        'scenes': [\n"
            "            {'clipType': 'dialogue', 'targetDurationSec': 2.5, 'locationId': 'gala', 'characterIds': ['claire', 'victor'], 'hasPeople': True,\n"
            "             'speakerId': 'claire', 'listenerId': 'victor', 'dialogueText': 'Check the date on the original patent, Victor.',\n"
            "             'mood': 'tension', 'cameraShot': 'tight push-in close-up', 'actionSummary': 'Claire places the leather folder on the marble table',\n"
            "             'visualDescription': 'Alternate opening confrontation in Gala Hall'},\n"
            "            {'clipType': 'silent_emotion', 'targetDurationSec': 2.4, 'locationId': 'gala', 'characterIds': ['victor'], 'hasPeople': True,\n"
            "             'speakerId': '', 'listenerId': '', 'dialogueText': '',\n"
            "             'mood': 'tension', 'cameraShot': 'tight reaction close-up', 'actionSummary': 'Victor stiffens in silent shock',\n"
            "             'visualDescription': 'Victor reacts sharply in Gala Hall'},\n"
            "            {'clipType': 'dialogue', 'targetDurationSec': 3.2, 'locationId': 'gala', 'characterIds': ['victor', 'claire'], 'hasPeople': True,\n"
            "             'speakerId': 'victor', 'listenerId': 'claire', 'dialogueText': 'You brought a fake into my hall?',\n"
            "             'mood': 'tension', 'cameraShot': 'low angle medium', 'actionSummary': 'Victor leans slightly forward with narrowed eyes',\n"
            "             'visualDescription': 'Victor challenges Claire in Gala Hall'},\n"
            "            {'clipType': 'silent_emotion', 'targetDurationSec': 3.2, 'locationId': 'gala', 'characterIds': ['claire'], 'hasPeople': True,\n"
            "             'speakerId': '', 'listenerId': '', 'dialogueText': '',\n"
            "             'mood': 'resolve', 'cameraShot': 'slow push-in close-up', 'actionSummary': 'Claire smiles subtly and turns toward the spotlight',\n"
            "             'visualDescription': 'Claire holds calm composure in Gala Hall'}\n"
            "        ]\n"
            "    }))\n"
            "elif 'Inspect the extracted video frames' in prompt:\n"
            "    if \"scene 'scene_02'\" in prompt:\n"
            "        # First 3 attempts fail on base prompt (triggers +1 tweak -> Tier 1), 4th passes!\n"
            "        c = st.get('qa_s2', 0) + 1; st['qa_s2'] = c; save()\n"
            "        if c <= 3:\n"
            "            print(json.dumps({'verdict': 'RETRY', 'reason': 'Hand distortion and static freeze', 'category': 'motion_freeze'}))\n"
            "        else:\n"
            "            print(json.dumps({'verdict': 'PASS', 'reason': 'Clean natural movement after prompt tweak'}))\n"
            "    elif \"scene 'scene_03'\" in prompt:\n"
            "        print(json.dumps({'verdict': 'TRIM_END', 'trimToSec': 2.1, 'reason': 'Minor end-frame morph only'}))\n"
            "    else:\n"
            "        print(json.dumps({'verdict': 'PASS', 'reason': 'Clean clip'}))\n"
            "elif 'ESCALATION STEP' in prompt:\n"
            "    print(json.dumps({'summary': 'Simplified hand motion and added steady framing', 'videoPrompt': 'Calm steady medium shot, subtle head nod, clean hand posture'}))\n"
            "elif 'Design ONE new scene to insert' in prompt:\n"
            "    if 'lightsaber' in prompt.lower():\n"
            "        print(json.dumps({'clipType': 'other_action', 'targetDurationSec': 3.0, 'locationId': 'gala', 'characterIds': ['claire'], 'hasPeople': True,\n"
            "                          'cameraShot': 'wide', 'actionSummary': 'Claire starts a lightsaber duel', 'visualDescription': 'Lightsaber fight'}))\n"
            "    else:\n"
            "        print(json.dumps({'clipType': 'dialogue', 'targetDurationSec': 3.0, 'locationId': 'gala', 'characterIds': ['claire'], 'hasPeople': True,\n"
            "                          'speakerId': 'claire', 'listenerId': 'victor', 'dialogueText': 'Look at the signature on the box.',\n"
            "                          'mood': 'triumph', 'cameraShot': 'medium close-up', 'actionSummary': 'Claire holds up the velvet box calmly',\n"
            "                          'visualDescription': 'Claire reveals the Pradize label'}))\n"
            "else:\n"
            "    print(json.dumps({'ok': True}))\n";
        requireW3d(f.write(pySrc) == pySrc.size(), "write mock script bytes");
    }

    NamedStubCli cliAstra(QStringLiteral("Codex - GPT-6.3-Astra (High)"), mockCliScript, false);
    NamedStubCli cliNeon(QStringLiteral("Antigravity - Gemini Neon (XHigh)"), mockCliScript, true);
    NamedStubCli cliClaude(QStringLiteral("Claude - Sonnet 4.6"), mockCliScript, false);
    NamedStubCli cliGrokMock(QStringLiteral("Grok"), mockCliScript, true);
    const QList<AbstractCli *> clis{&cliClaude, &cliNeon, &cliAstra, &cliGrokMock};

    {
        QSettings settings;
        settings.remove(QStringLiteral("World3dStudio"));
        TableGenerationSettings gSettings(workDir.absolutePath());
        ResearchStore store(workDir.absolutePath());
        WidgetWorld3dStudio studio(clis, &gSettings, &store, workDir.absolutePath());

        auto *comboScript = studio.findChild<QComboBox *>(QStringLiteral("comboWorld3dScriptCli"));
        auto *comboScene = studio.findChild<QComboBox *>(QStringLiteral("comboWorld3dSceneCli"));
        auto *comboPolicy = studio.findChild<QComboBox *>(QStringLiteral("comboWorld3dPolicyFallbackCli"));
        auto *comboFaceGen = studio.findChild<QComboBox *>(QStringLiteral("comboWorld3dFaceExprGenerator"));
        auto *comboNeed = studio.findChild<QComboBox *>(QStringLiteral("comboWorld3dSocialNeed"));
        auto *comboMech = studio.findChild<QComboBox *>(QStringLiteral("comboWorld3dMechanism"));
        auto *editIdea = studio.findChild<QPlainTextEdit *>(QStringLiteral("plainTextWorld3dIdea"));
        auto *spinMin = studio.findChild<QDoubleSpinBox *>(QStringLiteral("spinWorld3dTargetMinutes"));
        auto *spinImg = studio.findChild<QSpinBox *>(QStringLiteral("spinWorld3dImageRetries"));
        auto *spinVid = studio.findChild<QSpinBox *>(QStringLiteral("spinWorld3dVideoRetries"));
        auto *spinPolicyAfter = studio.findChild<QSpinBox *>(QStringLiteral("spinWorld3dPolicyFallbackAfter"));
        auto *spinExtras = studio.findChild<QSpinBox *>(QStringLiteral("spinWorld3dExtraWarningTakes"));
        requireW3d(spinExtras && spinExtras->value() == 1 && spinExtras->minimum() == 0 && spinExtras->maximum() == 2,
                   "Extra visual warning take budget available in Setup");
        auto *spinTwk = studio.findChild<QSpinBox *>(QStringLiteral("spinWorld3dTotalTweaks"));
        auto *spinParts = studio.findChild<QSpinBox *>(QStringLiteral("spinWorld3dTotalParts"));
        auto *spinBegins = studio.findChild<QSpinBox *>(QStringLiteral("spinWorld3dNumberOfBegins"));
        auto *spinMinBegin = studio.findChild<QSpinBox *>(QStringLiteral("spinWorld3dMinSecBegin"));
        auto *chk3dOnly = studio.findChild<QCheckBox *>(QStringLiteral("checkWorld3dOnly"));
        auto *humanReview = studio.findChild<QCheckBox *>(QStringLiteral("checkWorld3dHumanValidate"));
        auto *openReview = studio.findChild<QPushButton *>(QStringLiteral("buttonWorld3dOpenReview"));
        requireW3d(humanReview && humanReview->isChecked() && openReview && !openReview->isVisibleTo(&studio),
                   "Human review defaults on and the review screen waits for a 3D preview");
        humanReview->setChecked(false);
        auto *btnPrevApproved = studio.findChild<QPushButton *>(QStringLiteral("buttonWorld3dPreviewApprovedSoFar"));
        requireW3d(btnPrevApproved && btnPrevApproved->isEnabled(),
                   "Preview Approved So Far button exists and is enabled in Tab 4");
        auto *chkGrokGeneral = studio.findChild<QCheckBox *>(QStringLiteral("checkWorld3dGen_grok-cli"));
        auto *chkGeminiGeneral = studio.findChild<QCheckBox *>(QStringLiteral("checkWorld3dGen_gemini-browser"));

        requireW3d(comboScript && comboScript->currentText() == cliAstra.getName(),
                   "Script CLI defaults to Astra High");
        requireW3d(comboScene && comboScene->currentText() == cliNeon.getName(),
                   "Scene Breakdown CLI defaults to Gemini Neon XHigh");
        requireW3d(comboPolicy && comboPolicy->currentData().toString() == QStringLiteral("Grok"),
                   "Policy-block fallback CLI defaults to Grok");
        requireW3d(comboFaceGen && comboFaceGen->currentData().toString() == VideoGeneratorGrok::GENERATOR_ID,
                   "Preferred facial-expression video generator defaults to Grok (CLI)");
        requireW3d(spinPolicyAfter && spinPolicyAfter->value() == 2,
                   "Policy fallback after failed attempts defaults to 2");
        requireW3d(chkGrokGeneral && !chkGrokGeneral->isChecked(),
                   "Grok (CLI) is NOT auto-checked in general video generator pool (protects tight limits)");
        requireW3d(chkGeminiGeneral && chkGeminiGeneral->isChecked(),
                   "Standard Gemini generator IS auto-checked in general video generator pool");
        requireW3d(comboNeed && comboNeed->count() == 6 && !comboNeed->itemData(0, Qt::ToolTipRole).toString().isEmpty(),
                   "6 Social Needs loaded with tooltips");
        requireW3d(comboMech && comboMech->count() == 8 && !comboMech->itemData(0, Qt::ToolTipRole).toString().isEmpty(),
                   "8 Narrative Mechanisms loaded with tooltips");
        requireW3d(editIdea && editIdea->toPlainText().isEmpty(), "Idea defaults to empty");
        requireW3d(spinMin && qAbs(spinMin->value() - 5.0) < 0.01 && spinMin->minimum() >= 5.0,
                   "Target duration defaults to 5.0 min (minimum 5.0)");
        requireW3d(spinImg && spinImg->value() == 2 && spinVid && spinVid->value() == 3 && spinTwk && spinTwk->value() == 15,
                   "Retry limits default to Image=2, Video=3, TotalRetryAfterTweak=15");
        requireW3d(spinParts && spinParts->value() == 1, "Total parts defaults to 1");
        requireW3d(spinBegins && spinBegins->value() == 1 && spinMinBegin && spinMinBegin->value() == 10
                   && !spinMinBegin->isEnabled(),
                   "Min sec begin defaults to 10s and is disabled when Number of begins == 1");
        spinBegins->setValue(3);
        requireW3d(spinMinBegin->isEnabled(),
                   "Min sec begin becomes enabled when Number of begins > 1");

        // Verify mouse-wheel scrolling over unfocused Style combo does NOT flip Realistic -> Manga
        auto *comboStyle = studio.findChild<QComboBox *>(QStringLiteral("comboWorld3dStyle"));
        requireW3d(comboStyle && comboStyle->currentData().toString() == QStringLiteral("realistic"),
                   "Style defaults to realistic");
        requireW3d(chk3dOnly && chk3dOnly->isEnabled() && !chk3dOnly->isChecked(),
                   "3D generation only is enabled and unchecked by default in Realistic style");
        QWheelEvent wheelDown(QPointF(5, 5), QPointF(5, 5), QPoint(0, 0), QPoint(0, -120),
                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(comboStyle, &wheelDown);
        requireW3d(comboStyle->currentData().toString() == QStringLiteral("realistic"),
                   "Wheel event on unfocused Style combo must not silently switch Realistic to Manga");

        // Verify non-Realistic styles lock "3D generation only" CHECKED and DISABLED (unchangeable)
        const int mangaIdx = comboStyle->findData(QStringLiteral("manga"));
        const int cartoonIdx = comboStyle->findData(QStringLiteral("cartoon"));
        const int realisticIdx = comboStyle->findData(QStringLiteral("realistic"));
        requireW3d(mangaIdx >= 0 && cartoonIdx >= 0 && realisticIdx >= 0, "All styles present in combo");

        comboStyle->setCurrentIndex(mangaIdx);
        requireW3d(chk3dOnly->isChecked() && !chk3dOnly->isEnabled(),
                   "Selecting Manga forces 3D generation only checked and disabled");
        chk3dOnly->click();
        requireW3d(chk3dOnly->isChecked() && !chk3dOnly->isEnabled(),
                   "Clicking locked 3D-only checkbox in Manga style cannot uncheck it");

        comboStyle->setCurrentIndex(cartoonIdx);
        requireW3d(chk3dOnly->isChecked() && !chk3dOnly->isEnabled(),
                   "Selecting Cartoon keeps 3D generation only checked and disabled");

        comboStyle->setCurrentIndex(realisticIdx);
        requireW3d(chk3dOnly->isEnabled() && !chk3dOnly->isChecked(),
                   "Switching back to Realistic re-enables 3D generation only and restores Realistic preference");

        // Model-level enforcement: non-Realistic style forces threeDOnly=true on JSON load
        QJsonObject forcedObj;
        forcedObj.insert(QStringLiteral("styleId"), QStringLiteral("manga"));
        forcedObj.insert(QStringLiteral("threeDOnly"), false);
        const auto parsedMangaCfg = World3d::World3dConfig::fromJson(forcedObj);
        requireW3d(parsedMangaCfg.threeDOnly && parsedMangaCfg.effectiveThreeDOnly(),
                   "World3dConfig::fromJson enforces threeDOnly=true for non-Realistic styles");

        // Load a cached report into a blank project, then reopen it to check the save
        // and ensure a second import cannot replace the selected script.
        const QString labDir = workDir.absoluteFilePath(QStringLiteral("story-lab-project"));
        studio.setProjectDir(labDir);
        editIdea->setPlainText(QStringLiteral("A threatened nurse"));
        studio.saveManifestNow();
        const auto config = studio.currentState().config;
        const QJsonObject topic{{"id", "studio"}, {"idea", config.idea}, {"need", config.socialNeedId},
                                {"mechanism", config.narrativeMechanismId}, {"direction", config.openingIdea}};
        const auto key = QCryptographicHash::hash(QJsonDocument(QJsonArray{topic}).toJson()
            + "--parts 1 --seconds 300 --dialogue 70", QCryptographicHash::Sha256).toHex().left(16);
        const auto labCache = labDir + "/story_lab/" + key;
        QDir().mkpath(labCache);
        QFile result(labCache + "/results.json");
        const QString sample = QStringLiteral("=== PART 1 ===\nMAYA: \"Rosa saved my life.\"");
        const QJsonObject row{{"topic", topic}, {"mode", "revised"}, {"score", 82},
                              {"passed", true}, {"title", "Test"}, {"script", sample}};
        const QJsonObject data{{"results", QJsonArray{row}}, {"settings", QJsonObject{{"parts", 1}, {"seconds", 300}}}};
        requireW3d(result.open(QIODevice::WriteOnly), "Create Story Lab result fixture");
        result.write(QJsonDocument(data).toJson());
        result.close();
        auto *lab = studio.findChild<QPushButton *>("buttonWorld3dStoryLab");
        requireW3d(lab && lab->isEnabled(), "Story Lab button on blank project");
        spinParts->setValue(4);
        bool offersAudition = false;
        QTimer::singleShot(0, &studio, [&]() {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) return;
            auto *strategy = dialog->findChild<QComboBox *>("storyLabStrategy");
            auto *reader = dialog->findChild<QCheckBox *>("storyLabSecondReader");
            offersAudition = strategy && strategy->findData(QStringLiteral("audition")) >= 0
                           && strategy->findData(QStringLiteral("clarity")) >= 0
                           && strategy->findData(QStringLiteral("room")) >= 0
                           && strategy->findData(QStringLiteral("roomCompare")) >= 0
                           && strategy->findData(QStringLiteral("continuity")) >= 0
                           && reader && !reader->isChecked()
                           && strategy->findData(QStringLiteral("finalists")) >= 0;
            if (offersAudition)
            {
                strategy->setCurrentIndex(strategy->findData(QStringLiteral("roomCompare")));
                reader->setChecked(true);
            }
            dialog->reject();
        });
        lab->click();
        requireW3d(offersAudition, "Multipart Story Lab offers three independent pilots");
        spinParts->setValue(1);
        for (int i = 0; i < 2; ++i)
        {
            bool correct = false;
            QTimer::singleShot(0, &studio, [&]() {
                auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if (!dialog) return;
                auto *use = dialog->findChild<QPushButton *>("storyLabUse");
                auto *options = dialog->findChild<QComboBox *>("storyLabCandidates");
                auto *strategy = dialog->findChild<QComboBox *>("storyLabStrategy");
                correct = strategy && strategy->findData(QStringLiteral("audition")) < 0
                       && strategy->findData(QStringLiteral("finalists")) < 0
                       && strategy->findData(QStringLiteral("room")) < 0
                       && strategy->findData(QStringLiteral("roomCompare")) < 0
                       && strategy->findData(QStringLiteral("continuity")) < 0
                       && use && options && options->count() == 1 && use->isEnabled() == (i == 0);
                if (correct && i == 0) use->click();
                else dialog->reject();
            });
            lab->click();
            requireW3d(correct, "Story Lab enables adoption only before a script exists");
            studio.setProjectDir(labDir);
            const auto imported = studio.currentState();
            requireW3d(imported.refinedScript == sample && imported.scenes.isEmpty()
                       && imported.scriptReviewHistory.size() == 1 && imported.scriptReviewHistory.first().done,
                       "Story Lab reload preserves script, skips writing and waits for Step 3");
        }
    }

    // 6. Full 9-Step Workflow end-to-end (mock 3D renderer + alternating Gemini/Flow + voice lock + TRIM_END + Tier 1 escalation + Learning Journal)
    qputenv("QS_WORLD3D_ALLOW_SYNTH_VOICE_FALLBACK", "1");
    Mock3dRenderer mockRenderer;
    World3d::Abstract3dRenderer::ScopedOverride rendererGuard(&mockRenderer);

    // Reference checks must never render the episode when the user declines.
    {
        World3d::World3dProductionWorkflow preview;
        preview.setProjectDir(workDir.absoluteFilePath("reference-review"));
        auto &state = preview.mutableState();
        state.config.totalParts = 1;
        state.config.threeDOnly = true;
        World3d::World3dLocation shop;
        shop.id = "store";
        shop.name = "Luxury heels boutique";
        state.locations << shop;
        World3d::World3dCharacter customer;
        customer.id = "buyer";
        customer.name = "Anna";
        customer.gender = "female";
        customer.role = "heroine";
        customer.baseOutfit = "Grey sweater, jeans, trainers";
        state.characters << customer;
        World3d::World3dScene entry;
        entry.sceneId = "entry";
        entry.locationId = shop.id;
        entry.clipType = "silent_emotion";
        entry.characterIds = {customer.id};
        entry.actionSummary = "Anna enters the boutique.";
        auto insert = entry;
        insert.sceneId = "shoe";
        insert.hasPeople = false;
        insert.characterIds.clear();
        insert.clipType = "env_product";
        insert.actionSummary = "Burgundy heels on the velvet bench.";
        auto change = entry;
        change.sceneId = "new_pair";
        change.heroineOutfitChangesHere = true;
        change.outfitStateAfter = "Sweater, jeans, wearing burgundy heels";
        auto end = entry;
        end.sceneId = "ending";
        state.scenes = {entry, insert, change, end};
        state.world3dSceneSpec["sets"] = QJsonObject{{shop.id, QJsonObject{{"type", "hall"}}}};
        World3d::prepareStage(state);
        const auto shot = World3d::stageShot(state, insert);
        requireW3d(shot["set"].toObject()["type"] == "boutique"
                   && shot["shot"].toObject()["detail"] == "heels",
                   "Saved halls migrate to boutiques and shoe inserts never target a chair");
        const auto clothes = [&](const World3d::World3dScene &sc) {
            return World3d::stageShot(state, sc)["characters"].toArray().first().toObject()["baseOutfit"].toString();
        };
        requireW3d(clothes(entry) == customer.baseOutfit && clothes(change) == change.outfitStateAfter
                   && clothes(end) == change.outfitStateAfter, "Isolated renders remember wardrobe changes");
        World3d::World3dProductionWorkflow::RunContext review;
        int visits = 0;
        review.reviewStage = [&](const auto &cards, const QString &report) {
            requireW3d(cards.size() == 3 && !report.isEmpty(), "Sample one per outfit and prop");
            ++visits;
            return visits > 1;
        };
        const auto before = mockRenderer.renderedScenes.size();
        requireW3d(!awaitW3d(preview.runStep6Render3dWorld(review)).ok && visits == 1
                   && mockRenderer.renderedScenes.size() == before + 3 && state.scenes[0].rendered3dClipPath.isEmpty(),
                   "Declining reference review stops before full rendering");
        requireW3d(awaitW3d(preview.runStep6Render3dWorld(review)).ok && visits == 2
                   && mockRenderer.renderedScenes.size() == before + 7, "Reuse references and render after approval");
        requireW3d(preview.loadManifest() && awaitW3d(preview.runStep6Render3dWorld(review)).ok && visits == 2,
                   "Reference approval survives resume");
        auto cake = insert;
        cake.actionSummary = "A wedding cake decorated with sugar roses.";
        requireW3d(World3d::stageShot(state, cake)["shot"].toObject()["detail"] == "cake",
                   "Sugar roses on a cake remain a cake insert");
        auto item = insert;
        item.actionSummary.clear();
        item.visualDescription = "A book on a wooden counter.";
        requireW3d(World3d::stageShot(state, item)["shot"].toObject()["detail"] == "book",
                   "Fall back to the visual description when the action is empty");
        item.actionSummary = "Pricing display on an antique radio.";
        requireW3d(World3d::stageShot(state, item)["shot"].toObject()["approximateInsert"].toBool(),
                   "An unknown insert is flagged instead of being mistaken for icing or a document");
        const auto brief = World3d::designBrief(state, item);
        const auto initialRevision = World3d::renderRevision(state, item);
        const QJsonArray shapes{QJsonArray{"box", 0, 40, 0, 80, 60, 12, "#753815", "$25"}};
        requireW3d(!World3d::applyDesign(state, brief, QJsonArray{QJsonArray{"url", "bad"}})
                   && World3d::applyDesign(state, brief, shapes)
                   && !World3d::applyDesign(state, brief, shapes)
                   && World3d::stageShot(state, item)["shot"].toObject()["model"].toArray() == shapes
                   && World3d::renderRevision(state, item) != initialRevision,
                   "A validated model replaces an unknown insert and invalidates only its prior preview");
        requireW3d(!World3d::stageShot(state, insert)["shot"].toObject().contains("model"),
                   "Changing the clue with the same scene ID cannot leak the old model");
        item.actionSummary = "Wall clock reading 4:58.";
        requireW3d(World3d::stageShot(state, item)["shot"].toObject()["minutes"] == 298,
                   "Clock insert follows a specified time");
        item.visualDescription.clear();
        item.actionSummary = "A tablet playing security footage of the burgundy heels.";
        auto tablet = World3d::stageShot(state, item)["shot"].toObject();
        requireW3d(tablet["detail"] == "tablet" && tablet["screen"] == "footwear",
                   "Security footage stays inside the tablet");
        item.actionSummary = "A handheld tablet showing timestamped footage of the heels.";
        tablet = World3d::stageShot(state, item)["shot"].toObject();
        requireW3d(tablet["handheld"].toBool() && tablet["approximateInsert"].toBool()
                   && !tablet.contains("timecodes"), "Never invent a missing evidence time");
        item.actionSummary = "Tablet resting on a stand with timestamped incident reports at 13:15 and 14:25.";
        item.visualDescription = "Reports at 13:15 and 14:25.";
        tablet = World3d::stageShot(state, item)["shot"].toObject();
        requireW3d(!tablet["handheld"].toBool() && !tablet["approximateInsert"].toBool()
                   && tablet["timecodes"].toArray() == QJsonArray{"13:15", "14:25"},
                   "Distinct timestamps appear once in the order supplied");
        item.visualDescription.clear();
        item.actionSummary = "A tablet with a September assessment and incident logs.";
        requireW3d(World3d::stageShot(state, item)["shot"].toObject()["screen"] == "records",
                   "The same tablet supports a different screen without reusing footwear");
        item.actionSummary = "A tablet shows an unrecognised chart.";
        requireW3d(World3d::stageShot(state, item)["shot"].toObject()["approximateInsert"].toBool(),
                   "Unrecognised tablet content needs manual review");
        item.actionSummary = "A chestnut wool overcoat lapel in front of heels.";
        requireW3d(World3d::stageShot(state, item)["shot"].toObject()["detail"] == "lapel",
                   "Clothing in the foreground takes priority over background merchandise");
        item.actionSummary = "The folded jacket cuff reveals a blue stitch.";
        requireW3d(World3d::stageShot(state, item)["shot"].toObject()["detail"] == "cuff",
                   "Clothing evidence uses a macro insert");
        item.actionSummary = "A book lies open at a page with a handwritten stamp.";
        auto clue = World3d::stageShot(state, item)["shot"].toObject();
        requireW3d(clue["evidence"].toBool() && clue["approximateInsert"].toBool(),
                   "A later clue in the same book needs a separate review");
        item.actionSummary = "Twelve roses with a card reading For my darling Ruth.";
        clue = World3d::stageShot(state, item)["shot"].toObject();
        requireW3d(clue["detail"] == "bouquet" && clue["evidence"].toBool(),
                   "Sample a bouquet dedication independently of earlier flowers");
    }

    MockWorld3dVideoGen genGemini(QStringLiteral("world3d-test-gemini"), QStringLiteral("Test Gemini"), 10, false);
    MockWorld3dVideoGen genFlow(QStringLiteral("world3d-test-flow"), QStringLiteral("Test Flow"), 20, true);
    AbstractVideoGenerator::Recorder recG(&genGemini);
    AbstractVideoGenerator::Recorder recF(&genFlow);

    const QDir projDir(workDir.absoluteFilePath(QStringLiteral("project_full_run")));
    projDir.mkpath(QStringLiteral("."));
    TableGenerationSettings gSettings(workDir.absolutePath());
    ResearchStore rStore(workDir.absolutePath());

    World3d::World3dProductionWorkflow wf;
    wf.setProjectDir(projDir.absolutePath());
    auto &st = wf.mutableState();
    st.config.idea = QStringLiteral("An underestimated designer reveals her Pradize collection at a gala.");
    st.config.socialNeedId = QStringLiteral("significance");
    st.config.narrativeMechanismId = QStringLiteral("status_reversal");
    st.config.targetDurationSec = 300;
    st.config.styleId = QStringLiteral("realistic");
    st.config.threeDOnly = false;
    st.config.fashionUpgradeEnabled = true;
    st.config.useNativeFlowAudio = false;
    st.config.videoGeneratorIds = {genGemini.getId(), genFlow.getId()};
    // Disable live Grok preferred/fallback in Test 6 so Test 6 stays 100% offline & tests Gemini/Flow alternation cleanly
    st.config.preferredFaceVideoGeneratorId.clear();
    st.config.policyFallbackCliName.clear();
    st.config.imageRetryLimit = 2;
    st.config.videoRetryLimit = 3;
    st.config.totalRetryAfterTweakLimit = 15;

    World3d::World3dProductionWorkflow::RunContext ctx;
    ctx.scriptCli = &cliAstra;
    ctx.sceneBreakdownCli = &cliNeon;
    ctx.reviewCli = &cliClaude;
    ctx.threeDGenCli = &cliAstra;
    ctx.imageRegenCli = &cliNeon;
    ctx.qaCli = &cliClaude;
    ctx.generationSettings = &gSettings;
    ctx.researchStore = &rStore;
    ctx.workingDirPath = workDir.absolutePath();

    requireW3d(st.config.humanValidate3dFirst && World3d::World3dConfig::fromJson({}).humanValidate3dFirst,
               "Human 3D review defaults on for new projects and manifests without a saved choice");
    auto optedOut = st.config;
    optedOut.humanValidate3dFirst = false;
    requireW3d(!World3d::World3dConfig::fromJson(optedOut.toJson()).humanValidate3dFirst,
               "An explicit opt-out survives saving and loading");
    const auto paused = awaitW3d(wf.runFullPipeline(ctx));
    requireW3d(paused.ok && st.stage == QLatin1String("AWAITING_3D_APPROVAL")
               && QFileInfo::exists(paused.outputPath) && !genGemini.callCount && !genFlow.callCount,
               "Full pipeline pauses before spending generation quota");
    const auto renderedCount = mockRenderer.renderedScenes.size();
    requireW3d(wf.approve3dPart(1).ok, "Human can approve the complete preview");
    const auto fullRes = awaitW3d(wf.runFullPipeline(ctx));
    requireW3d(mockRenderer.renderedScenes.size() == renderedCount, "Approved 3D reused on resume");
    st.config.humanValidate3dFirst = false;
    requireW3d(fullRes.ok, std::string("Full 9-step workflow failed: ") + fullRes.message.toStdString());
    requireW3d(QFileInfo::exists(fullRes.outputPath), "assembled final MP4 exists");
    requireW3d(wf.state().scriptReviewHistory.size() == 2 && wf.state().scriptReviewHistory.last().done,
               "Step 2 script review looped until done=true");
    requireW3d(wf.state().characters.size() == 2
               && wf.state().characters[0].voiceId != wf.state().characters[1].voiceId,
               "Step 3 locked unique Kokoro voices per character");

    // Product and environment inserts must use the same video pass as dialogue.
    bool foundUpgrade = false;
    bool foundEnvStyled = false;
    for (const auto &sc : wf.state().scenes)
    {
        if (sc.isFashionUpgrade)
        {
            foundUpgrade = true;
            requireW3d(!sc.hasPeople
                       && st.config.videoGeneratorIds.contains(sc.usedVideoGeneratorId)
                       && sc.finalClipPath != sc.voiced3dClipPath
                       && QFileInfo::exists(sc.finalClipPath),
                       "Product insert uses realistic video with the Pradize overlay");
        }
        else if (!sc.hasPeople && sc.clipType == QLatin1String("env_product"))
        {
            foundEnvStyled = true;
            requireW3d(st.config.videoGeneratorIds.contains(sc.usedVideoGeneratorId)
                       && sc.finalClipPath != sc.voiced3dClipPath
                       && QFileInfo::exists(sc.finalClipPath),
                       "Environment insert uses realistic video");
        }
    }
    requireW3d(foundUpgrade, "Step 5 inserted fashion upgrade scene");
    requireW3d(foundEnvStyled, "Step 7 generated video for an environment insert");

    // Verify silent scenes explicitly forbid lip movement while dialogue scenes allow speaker lip movement!
    bool sawSilentClosedMouthPrompt = false;
    bool sawDialogueSpeakerPrompt = false;
    for (const QString &vp : genGemini.seenPrompts + genFlow.seenPrompts)
    {
        if (vp.contains(QStringLiteral("SILENT SHOT")) && vp.contains(QStringLiteral("ZERO lip movement")))
        {
            sawSilentClosedMouthPrompt = true;
        }
        if (vp.contains(QStringLiteral("Spoken dialogue with exact lip-sync"))
            && vp.contains(QStringLiteral("saying the exact words:")))
        {
            sawDialogueSpeakerPrompt = true;
        }
    }
    requireW3d(sawSilentClosedMouthPrompt,
               "Silent scenes explicitly instruct mouth closed / ZERO lip movement (prevents silent talking bug)");
    requireW3d(sawDialogueSpeakerPrompt,
               "Dialogue scenes explicitly instruct speaker lip movement");

    // Verify Step 7 alternated BOTH checked video generators & respected Start+End capability
    requireW3d(genGemini.callCount >= 1 && genFlow.callCount >= 1,
               "Step 7 alternated across both checked video generators");
    requireW3d(genGemini.seenImageCounts.contains(1),
               "non-StartEnd backend received Start frame only");
    requireW3d(genFlow.seenImageCounts.contains(2),
               "Start+End capable backend received both Start and End frames");

    // Verify exact tweak counting (scene_02 failed 3 consecutive attempts -> +1 tweak -> Tier 1 -> passed on 4th!)
    requireW3d(wf.state().totalTweaksUsed == 1,
               "3 failed attempts on same prompt counted as exactly 1 retry after tweak");
    bool sawScene2Escalated = false;
    bool sawScene3Trimmed = false;
    for (const auto &sc : wf.state().scenes)
    {
        if (sc.sceneId == QLatin1String("scene_02"))
        {
            sawScene2Escalated = (sc.escalationTier == 1 && sc.state == QLatin1String("APPROVED"));
            requireW3d(!sc.voiceAudioPath.isEmpty() && QFileInfo::exists(sc.voiceAudioPath),
                       "dialogue scene kept locked Kokoro voice track");
            const auto meta = awaitW3d(VideoClipProcessing::probeMetadata(sc.finalClipPath));
            requireW3d(meta.hasAudio, "remuxed Step 7 final clip carries locked voice+music audio track");
        }
        if (sc.sceneId == QLatin1String("scene_03"))
        {
            sawScene3Trimmed = (qAbs(sc.trimToSec - 2.1) < 0.05 && sc.state == QLatin1String("APPROVED"));
        }
    }
    requireW3d(sawScene2Escalated, "scene_02 passed after Tier 1 text prompt tweak");
    requireW3d(sawScene3Trimmed, "scene_03 salvaged via TRIM_END fast-path");

    // Verify Learning Journal recorded the resolved motion_freeze fix in working directory
    World3d::World3dLearningJournal journal(workDir.absolutePath());
    requireW3d(QFileInfo::exists(journal.filePath()) && !journal.entries().isEmpty(),
               "Learning journal persisted to working directory");
    requireW3d(journal.entries().last().resolved && journal.entries().last().fixTier == 1,
               "Learning journal recorded resolved Tier 1 fix");

    // 7. Interactive human actions: Scene Insertion (valid + forbidden combat guard) & Single-Scene Regeneration
    const auto badInsert = awaitW3d(wf.insertSceneWithAi(ctx, 1, QStringLiteral("Add a lightsaber duel"), false));
    requireW3d(!badInsert.ok, "simple-action guard blocks inserting a lightsaber duel scene");

    const int beforeCount = int(wf.state().scenes.size());
    const auto goodInsert = awaitW3d(wf.insertSceneWithAi(ctx, 1, QStringLiteral("Add Claire revealing the Pradize label"), true));
    requireW3d(goodInsert.ok && wf.state().scenes.size() == beforeCount + 1,
               "valid AI scene insertion succeeded, rendered, and re-assembled");

    // 8. Verify 3D-only mode skips Step 7 video generators completely
    {
        const int beforeCalls = genGemini.callCount + genFlow.callCount;
        const QDir only3dDir(workDir.absoluteFilePath(QStringLiteral("project_3d_only")));
        only3dDir.mkpath(QStringLiteral("."));
        World3d::World3dProductionWorkflow wf3d;
        wf3d.setProjectDir(only3dDir.absolutePath());
        auto &s3 = wf3d.mutableState();
        s3.config.idea = QStringLiteral("Manga style 3D only test");
        s3.config.styleId = QStringLiteral("manga");
        s3.config.threeDOnly = true;
        s3.config.targetDurationSec = 300;
        const auto r3 = awaitW3d(wf3d.runFullPipeline(ctx));
        requireW3d(r3.ok && QFileInfo::exists(r3.outputPath), "3D-only mode assembled cleanly");
        requireW3d((genGemini.callCount + genFlow.callCount) == beforeCalls,
                   "3D-only mode made ZERO Step 7 video generator calls");
        requireW3d(mockRenderer.seenStyles.contains(QStringLiteral("manga")),
                   "3D renderer received selected styleId ('manga') in Step 6");
    }

    // 8b. Verify Multi-Begin (3 begins, > 10s complete scenes, consistent faces & background) + Multi-Part (3 parts: Part 1 first, then Part 2 on demand)
    {
        // Deterministic opening prefix count check: strictly > 10s without ever splitting a scene
        QList<World3d::World3dScene> sampleSeq;
        for (double d : {5.0, 5.0, 2.5, 4.0})
        {
            World3d::World3dScene sc;
            sc.partNumber = 1;
            sc.targetDurationSec = d;
            sampleSeq << sc;
        }
        requireW3d(World3d::computeOpeningPrefixCount(sampleSeq, 10) == 3,
                   "computeOpeningPrefixCount accumulates complete scenes until strictly > 10s (5+5=10 not > 10, so takes 3rd scene = 12.5s)");

        const QDir mpDir(workDir.absoluteFilePath(QStringLiteral("project_multipart_begins")));
        mpDir.mkpath(QStringLiteral("."));
        World3d::World3dProductionWorkflow wfMp;
        wfMp.setProjectDir(mpDir.absolutePath());
        auto &smp = wfMp.mutableState();
        smp.config.idea = QStringLiteral("Nine-minute 3-part gala thriller with 3 alternate openings");
        smp.config.targetDurationSec = 540; // 9 min
        smp.config.totalParts = 3;
        smp.config.numberOfBegins = 3;
        smp.config.minSecBegin = 10;
        smp.config.threeDOnly = true;

        // Seed 9 complete scenes across 3 parts (3 scenes per part, each 4.0s -> Part 1 prefix > 10s takes 3 scenes = 12s)
        smp.initialScript = QStringLiteral("3-part script");
        smp.refinedScript = smp.initialScript;
        World3d::World3dReviewRound doneRev;
        doneRev.done = true;
        smp.scriptReviewHistory << doneRev;
        smp.sceneReviewHistory << doneRev;

        World3d::World3dCharacter ch1;
        ch1.id = QStringLiteral("claire"); ch1.name = QStringLiteral("Claire"); ch1.gender = QStringLiteral("female");
        World3d::World3dCharacter ch2;
        ch2.id = QStringLiteral("victor"); ch2.name = QStringLiteral("Victor"); ch2.gender = QStringLiteral("male");
        smp.characters << ch1 << ch2;
        World3d::assignLockedCharacterVoices(smp.characters);

        World3d::World3dLocation loc;
        loc.id = QStringLiteral("gala"); loc.name = QStringLiteral("Gala Hall");
        smp.locations << loc;

        for (int p = 1; p <= 3; ++p)
        {
            for (int k = 1; k <= 4; ++k)
            {
                World3d::World3dScene sc;
                sc.sceneId = QStringLiteral("p%1_s%2").arg(p).arg(k);
                sc.partNumber = p;
                sc.clipType = (k % 2 == 1) ? QStringLiteral("dialogue") : QStringLiteral("silent_emotion");
                sc.targetDurationSec = 4.0;
                sc.locationId = QStringLiteral("gala");
                sc.characterIds = {QStringLiteral("claire"), QStringLiteral("victor")};
                sc.hasPeople = true;
                if (sc.clipType == QLatin1String("dialogue"))
                {
                    sc.speakerId = (k == 1) ? QStringLiteral("claire") : QStringLiteral("victor");
                    sc.listenerId = (k == 1) ? QStringLiteral("victor") : QStringLiteral("claire");
                    sc.dialogueText = QStringLiteral("Part %1 line %2 holds everyone in suspense.").arg(p).arg(k);
                }
                sc.actionSummary = QStringLiteral("Calm grounded stance");
                sc.visualDescription = QStringLiteral("Gala confrontation part %1 beat %2").arg(p).arg(k);
                smp.scenes << sc;
            }
        }

        // Run Part 1 ONLY first!
        const auto p1Res = awaitW3d(wfMp.runFullPipeline(ctx, /*targetPartNumber=*/1));
        requireW3d(p1Res.ok && QFileInfo::exists(p1Res.outputPath), "Multi-part Part 1 rendered & assembled cleanly");
        requireW3d(wfMp.state().isPartRendered(1), "Part 1 is rendered");
        requireW3d(!wfMp.state().isPartRendered(2) && !wfMp.state().isPartRendered(3),
                   "Parts 2 and 3 are NOT rendered yet until viewers ask for the next part");
        requireW3d(wfMp.state().beginVariants.size() == 3, "Generated all 3 Begin opening variants");
        for (const auto &bv : wfMp.state().beginVariants)
        {
            requireW3d(bv.totalDurationSec() > 10.0,
                       "Every Begin variant uses complete small scenes strictly exceeding minSecBegin (> 10s)");
            requireW3d(QFileInfo::exists(bv.preview3dPath),
                       "Every Begin variant produced a standalone preview clip for human comparison");
            for (const auto &bsc : bv.scenes)
            {
                requireW3d(bsc.locationId == QStringLiteral("gala"),
                           "Alternate begin keeps background/location consistent");
                for (const QString &cid : bsc.characterIds)
                {
                    requireW3d(cid == QStringLiteral("claire") || cid == QStringLiteral("victor"),
                               "Alternate begin keeps character faces & locked voices consistent");
                }
            }
        }

        // Pick Begin #2 and re-assemble Part 1 cleanly without re-rendering!
        wfMp.selectBeginVariant(1);
        const auto b2Asm = awaitW3d(wfMp.assembleFinalVideo(true, 1));
        requireW3d(b2Asm.ok && QFileInfo::exists(b2Asm.outputPath) && b2Asm.outputPath.contains(QStringLiteral("_part1_b2")),
                   "Selecting Begin #2 assembles Part 1 using the chosen opening variant");

        // Now simulate audience asking for Part 2 -> generate Part 2 on demand while Part 3 still waits!
        const auto p2Res = awaitW3d(wfMp.runFullPipeline(ctx, /*targetPartNumber=*/2));
        requireW3d(p2Res.ok && QFileInfo::exists(p2Res.outputPath), "Part 2 generated cleanly on demand");
        requireW3d(wfMp.state().isPartRendered(2) && !wfMp.state().isPartRendered(3),
                   "Part 2 rendered while Part 3 still waits until requested");

        smp.config.threeDOnly = false;
        smp.config.humanValidate3dFirst = true;
        smp.config.useNativeFlowAudio = false;
        smp.config.videoGeneratorIds = st.config.videoGeneratorIds;
        smp.config.preferredFaceVideoGeneratorId.clear();
        const auto blocked = awaitW3d(wfMp.runStep7To9StyledVideoAndQa(ctx, -1, 1));
        requireW3d(!blocked.ok && blocked.message.contains("human approval"),
                   "Direct Step 7 waits for part approval");
        requireW3d(!awaitW3d(wfMp.runStep7To9BeginVariantsOnly(ctx)).ok,
                   "Alternate opening generation also waits for approval");
        requireW3d(wfMp.approve3dPart(1).ok && wfMp.loadManifest()
                   && wfMp.check3dApproval(1).ok && !wfMp.check3dApproval(2).ok,
                   "Approval survives reload and applies only to the reviewed part");
        const auto &opening = wfMp.state().scenes.first();
        const auto forward = World3d::stageShot(wfMp.state(), opening);
        auto reverseScene = opening;
        std::reverse(reverseScene.characterIds.begin(), reverseScene.characterIds.end());
        std::swap(reverseScene.speakerId, reverseScene.listenerId);
        const auto reverse = World3d::stageShot(wfMp.state(), reverseScene);
        requireW3d(forward["set"] == reverse["set"] && forward["set"].toObject()["marks"].toObject().size() == 2,
                   "Changing speakers retains both world positions");
        wfMp.mutableState().scenes[0].cameraShot = QStringLiteral("changed after approval");
        requireW3d(!wfMp.check3dApproval(1).ok && !wfMp.approve3dPart(1).ok,
                   "Changing the reviewed shot requires a fresh preview");
        const int beforeUpgrade = genGemini.callCount + genFlow.callCount;
        requireW3d(wfMp.approve3dPart(2).ok, "Part 2 preview can be reviewed independently");
        const auto upgrade = awaitW3d(wfMp.runStep7To9StyledVideoAndQa(ctx, -1, 2));
        requireW3d(upgrade.ok && genGemini.callCount + genFlow.callCount > beforeUpgrade
                   && !wfMp.check3dApproval(1).ok,
                   "Switching from 3D-only to Realistic upgrades the approved part only");

        auto offlineCtx = ctx;
        offlineCtx.enableGeminiWebImageFallback = false;
        const int beforeFull = genGemini.callCount + genFlow.callCount;
        requireW3d(!wfMp.approve3dPart(0).ok, "Combined approval requires a current full preview");
        requireW3d(!awaitW3d(wfMp.assembleFinalVideo(false, 0)).ok,
                   "Realistic assembly refuses to substitute 3D clips");
        const auto fullPreview = awaitW3d(wfMp.runFullPipeline(offlineCtx, 0));
        requireW3d(fullPreview.ok && fullPreview.outputPath == smp.partPreview3dPaths.value(0)
                   && QFileInfo::exists(fullPreview.outputPath)
                   && genGemini.callCount + genFlow.callCount == beforeFull,
                   "Full run returns the combined preview before making backend calls");
        const auto beforeResume = mockRenderer.renderedScenes.size();
        requireW3d(wfMp.approve3dPart(0).ok && wfMp.loadManifest() && wfMp.check3dApproval(0).ok,
                   "One approval persists for all parts");
        const auto allParts = awaitW3d(wfMp.runFullPipeline(offlineCtx, 0));
        requireW3d(allParts.ok && QFileInfo::exists(smp.partAssembledVideoPaths.value(0))
                   && QFileInfo::exists(smp.partAssembledVideoPaths.value(3))
                   && mockRenderer.renderedScenes.size() == beforeResume,
                   "Full resume reuses the 3D preview and generates the remaining parts");
    }

    // 8c. Verify Chunked Step 3a+3b (long multi-block script) AND WebGL stage renderer (manga style)
    {
        const QDir chunkDir(workDir.absoluteFilePath(QStringLiteral("project_chunked_step3")));
        chunkDir.mkpath(QStringLiteral("."));
        World3d::World3dProductionWorkflow wfChunk;
        wfChunk.setProjectDir(chunkDir.absolutePath());
        auto &scSt = wfChunk.mutableState();
        scSt.config.idea = QStringLiteral("Courtroom drama");
        scSt.config.targetDurationSec = 360;
        scSt.config.totalParts = 2;
        scSt.config.styleId = QStringLiteral("manga");
        scSt.config.threeDOnly = true;
        QString longScript = QStringLiteral("=== PART 1 ===\n\n[At a crowded press conference hall with flashing cameras.]\n\n");
        for (int k = 0; k < 18; ++k)
        {
            longScript += QStringLiteral("MARA: \"This is long line %1 building emotional courtroom stakes.\"\n\n").arg(k);
        }
        longScript += QStringLiteral("=== PART 2 ===\n\n[Inside the crowded courtroom with mahogany witness stand.]\n\n");
        for (int k = 0; k < 18; ++k)
        {
            longScript += QStringLiteral("MARA: \"Page ninety-two proves who sat at that machine in beat %1.\"\n\n").arg(k);
        }
        scSt.initialScript = longScript;
        scSt.refinedScript = longScript;
        const auto rChunk = awaitW3d(wfChunk.runStep3SceneBreakdown(ctx));
        requireW3d(rChunk.ok && wfChunk.state().completedScriptBlockCount >= 2 && wfChunk.state().scenes.size() >= 2,
                   "Chunked Step 3a+3b splits long scripts across multiple small resumable blocks");
    }

    // Test the rigged WebGL stage directly (no mock override)
    {
        World3d::Abstract3dRenderer::ScopedOverride clearOverride(nullptr);
        const auto *realRenderer = World3d::Abstract3dRenderer::activeRenderer();
        requireW3d(realRenderer->isAvailable(), "World3D stage renderer is available");
        World3d::Abstract3dRenderer::RenderRequest rr;
        rr.sceneId = QStringLiteral("soft_manga_smoke");
        rr.styleId = QStringLiteral("manga");
        rr.durationSec = 1.2;
        rr.width = 240;
        rr.height = 426;
        rr.fps = 12;
        rr.outputDir = workDir.absoluteFilePath(QStringLiteral("soft_3d_out"));
        rr.scene.sceneId = rr.sceneId;
        rr.scene.clipType = QStringLiteral("dialogue");
        rr.scene.hasPeople = true;
        rr.scene.speakerId = QStringLiteral("mara");
        rr.location.name = QStringLiteral("Courtroom");
        World3d::World3dCharacter c;
        c.id = QStringLiteral("mara"); c.gender = QStringLiteral("female");
        rr.characters << c;
        const auto softRes = awaitW3d(realRenderer->renderScene(rr));
        requireW3d(softRes.error.isEmpty() && QFileInfo::exists(softRes.videoPath)
                   && QFileInfo::exists(softRes.startFramePath) && QFileInfo::exists(softRes.endFramePath),
                   "Built-in 3D renderer produced real MP4 + start/end PNG keyframes");
    }

    // 9. Automatic publishing requires permission for each saved cut.
    {
        requireW3d(!AbstractGenerationMethod::isAutoGenerationAvailable(QStringLiteral("world_3d")),
                   "world_3d method excluded from automatic batch generation");
        const QDir pubWd(workDir.absoluteFilePath(QStringLiteral("pub_check_wd")));
        pubWd.mkpath(QStringLiteral("."));
        TableProjects projects(pubWd.absolutePath());
        TableVideos videos(pubWd.absolutePath());
        TableAccounts accounts(pubWd.absolutePath());
        PreferredHashtags tags(pubWd.absolutePath());
        FavoriteHooks favHooks(pubWd.absolutePath());

        const int row = projects.addProjectForMethod(QStringLiteral("world_3d"), QStringLiteral("3D Drama"));
        const QUuid pid = projects.projectId(row);
        const QUuid vid = videos.addVideo({}, {}, QStringLiteral("original"), pid);
        const QString code = videos.recordFromId(vid)->shortCode;
        const QDir gDir = projects.generationDir(row, code);
        QFile::copy(fullRes.outputPath, gDir.absoluteFilePath(QStringLiteral("world3d_video.mp4")));

        PanePublishing pub(&accounts, &projects, &videos, {&cliAstra}, nullptr, &tags, &favHooks);
        const QUuid second = videos.addVideo({}, {}, QStringLiteral("original"), pid);
        const QString secondCode = videos.recordFromId(second)->shortCode;
        const QDir secondDir = projects.generationDir(row, secondCode);
        requireW3d(QFile::copy(fullRes.outputPath, secondDir.filePath("world3d_part1.mp4")),
                   "Second version saved");
        requireW3d(pub.countEligibleCreatives(10, true) == 0 && pub.collectEligibleCreatives(10, true).isEmpty(),
                   "Existing and new world_3d videos start in manual mode");
        requireW3d(World3dGenerationMethod::setAutoPublishEnabled(gDir, code, true)
                   && !World3dGenerationMethod::autoPublishEnabled(gDir, secondCode)
                   && !World3dGenerationMethod::autoPublishEnabled(secondDir, secondCode),
                   "Permission is specific to one version and short code");
        const auto eligible = pub.collectEligibleCreatives(10, true);
        requireW3d(pub.countEligibleCreatives(10, true) == 1 && eligible.size() == 1
                   && eligible.first().shortCode == code, "Only the selected opening enters Workflow");
        requireW3d(World3dGenerationMethod::setAutoPublishEnabled(gDir, code, false)
                   && pub.collectEligibleCreatives(10, true).isEmpty()
                   && pub.countEligibleCreatives(10, true) == 0, "Manual mode removes eligibility");
        PanePublishing::PublishJobConfig config;
        config.dryRun = true;
        config.targets.append({QStringLiteral("tiktok"), QStringLiteral("TikTok"), QStringLiteral("test")});
        PanePublishing::ScheduledItem stale;
        stale.creative = eligible.first();
        stale.target = config.targets.first();
        requireW3d(pub.appendToPublishQueue(config, {stale}, false) == 0,
                   "Revoked versions cannot be added from a stale review");
    }

    // 10. Verify CliGrok + VideoGeneratorGrok + Preferred Face Expression (skip on limit) + Policy-Block Fallback (image & video)
    {
        // 10a. CliGrok registry, capabilities, flags, model parser, and error classification
        AbstractCli *grokCli = AbstractCli::findByName(QStringLiteral("Grok"), false);
        requireW3d(grokCli != nullptr, "CliGrok registered via DECLARE_CLI in common/aicli");
        requireW3d(grokCli->getExecutable() == QStringLiteral("grok"), "CliGrok executable is 'grok'");
        requireW3d(grokCli->canGenSvg() && grokCli->canGenImages()
                   && !grokCli->canGenVideosFromText() && grokCli->canGenVideoFromImages()
                   && grokCli->canWebSearch(),
                   "CliGrok declares verified SVG, image, image-to-video, and web-search capabilities");
        requireW3d(grokCli->promptViaStdin(), "CliGrok reads prompts via stdin");
        const QStringList gArgs = grokCli->promptArgs();
        requireW3d(!gArgs.isEmpty() && gArgs.last() == QStringLiteral("-p") && !gArgs.contains(QStringLiteral("-")),
                   "CliGrok passes bare -p at end (no '-' literal) so stdin is read cleanly");
        requireW3d(grokCli->classifyError(QStringLiteral("Weekly limit reached (429)")) == CliErrorKind::QuotaExceeded,
                   "CliGrok classifies weekly/429 limit as QuotaExceeded");
        requireW3d(grokCli->classifyError(QStringLiteral("Not logged in. Run grok login.")) == CliErrorKind::AuthRequired,
                   "CliGrok classifies login errors as AuthRequired");

        const auto parsedModels = CliGrok::parseModelsOutput(QStringLiteral(
            "Available models:\n  - default\n  * grok-4.7 (default)\n  - grok-4.6\n  - claude-opus-5-6\n  - gemini-4-neon\n"));
        requireW3d(parsedModels.size() == 4
                   && parsedModels[0].slug == QStringLiteral("grok-4.7")
                   && parsedModels[2].slug == QStringLiteral("grok-4.6"),
                   "CliGrok::parseModelsOutput keeps only xAI grok-* models with Medium/High effort");

        // 10b. VideoGeneratorGrok registration & conservative defaults
        const auto &allGens = AbstractVideoGenerator::ALL_VIDEO_GENERATORS();
        requireW3d(allGens.contains(VideoGeneratorGrok::GENERATOR_ID), "VideoGeneratorGrok registered as 'grok-cli'");
        auto *grokGen = allGens.value(VideoGeneratorGrok::GENERATOR_ID);
        requireW3d(grokGen->defaultUsageWeight() == 0,
                   "VideoGeneratorGrok defaultUsageWeight is 0 so normal auto-batches never waste Grok quota");
        const auto grokCaps = grokGen->capabilities();
        requireW3d(grokCaps.supportsSubjectReferenceImages && !grokCaps.supportsStartEndFrames
                   && grokCaps.supportsStrictFirstFrameLock && grokCaps.maxDurationSec == 15,
                   "VideoGeneratorGrok capabilities match private-inference image_to_video / reference_to_video");

        // 10c. VideoGeneratorGrok::generateWithCli with offline stub CLI (success, quotaExceeded, policy rejected)
        const QString stubGrokVidScript = workDir.absoluteFilePath(QStringLiteral("stub_grok_video_cli.py"));
        const QString sampleMp4 = workDir.absoluteFilePath(QStringLiteral("stub_grok_sample.mp4"));
        requireW3d(makeSolidTestMp4(sampleMp4, 2.5, QStringLiteral("orange")), "create sample mp4 for grok stub");
        const QString sampleRefImg = workDir.absoluteFilePath(QStringLiteral("stub_grok_ref.png"));
        {
            QImage refImg(160, 288, QImage::Format_RGB32);
            refImg.fill(Qt::darkCyan);
            requireW3d(refImg.save(sampleRefImg), "save sample ref png");
        }
        {
            QFile f(stubGrokVidScript);
            requireW3d(f.open(QIODevice::WriteOnly), "write stub_grok_video_cli.py");
            const QByteArray py =
                "import os, shutil, sys\n"
                "prompt = sys.stdin.read()\n"
                "mode = os.environ.get('QS_STUB_GROK_MODE', 'ok')\n"
                "if mode == 'quota':\n"
                "    print('Error: Weekly limit reached for video generation', file=sys.stderr)\n"
                "    sys.exit(1)\n"
                "if mode == 'policy':\n"
                "    print('Error: Request blocked due to content safety policies', file=sys.stderr)\n"
                "    sys.exit(1)\n"
                "dst = os.path.join(os.getcwd(), 'grok_clip.mp4')\n"
                "shutil.copyfile(" + QJsonDocument(QJsonArray{sampleMp4}).toJson(QJsonDocument::Compact).mid(1).chopped(1) + ", dst)\n"
                "print(dst)\n";
            requireW3d(f.write(py) == py.size(), "write stub_grok_video_cli bytes");
        }
        NamedStubCli stubGrokCli(QStringLiteral("Grok"), stubGrokVidScript, true);
        const QString gTestOut = workDir.absoluteFilePath(QStringLiteral("grok_cli_gen_out"));
        qputenv("QS_STUB_GROK_MODE", "ok");
        const auto gOk = awaitW3d(VideoGeneratorGrok::generateWithCli(
            &stubGrokCli, QStringLiteral("Subtle emotional glance"), {sampleRefImg}, gTestOut, {}));
        requireW3d(!gOk.videoPath.isEmpty() && QFileInfo::exists(gOk.videoPath) && !gOk.quotaExceeded && !gOk.rejected,
                   "VideoGeneratorGrok::generateWithCli succeeds and extracts produced MP4");
        qputenv("QS_STUB_GROK_MODE", "quota");
        const auto gQuota = awaitW3d(VideoGeneratorGrok::generateWithCli(
            &stubGrokCli, QStringLiteral("Subtle emotional glance"), {sampleRefImg}, gTestOut, {}));
        requireW3d(gQuota.videoPath.isEmpty() && gQuota.quotaExceeded,
                   "VideoGeneratorGrok::generateWithCli maps weekly/rate limit to quotaExceeded=true");
        qputenv("QS_STUB_GROK_MODE", "policy");
        const auto gPol = awaitW3d(VideoGeneratorGrok::generateWithCli(
            &stubGrokCli, QStringLiteral("Blocked prompt"), {sampleRefImg}, gTestOut, {}));
        requireW3d(gPol.videoPath.isEmpty() && gPol.rejected && !gPol.quotaExceeded,
                   "VideoGeneratorGrok::generateWithCli maps content safety refusal to rejected=true");
        qunsetenv("QS_STUB_GROK_MODE");

        // 10d. Preferred Face-Expression generator ('silent_emotion' ONLY) + seamless skip on quota limit
        class MockQuotaAfterOneGen final : public AbstractVideoGenerator
        {
        public:
            mutable int callCount = 0;
            QString getId() const override { return QStringLiteral("mock-pref-face"); }
            QString getName() const override { return QStringLiteral("Mock Preferred Face"); }
            int defaultUsageWeight() const override { return 0; }
            QCoro::Task<Result> generate(const QString &, const QStringList &,
                                         const QString &outputDir, const QVariantMap &) const override
            {
                co_await QCoro::sleepFor(std::chrono::milliseconds(5));
                ++callCount;
                Result r;
                if (callCount == 1)
                {
                    QDir{}.mkpath(outputDir);
                    const QString p = QDir(outputDir).absoluteFilePath(QStringLiteral("face_ok.mp4"));
                    requireW3d(makeSolidTestMp4(p, 3.0, QStringLiteral("gold")), "encode face_ok mp4");
                    r.videoPath = p;
                    r.promptSubmitted = true;
                }
                else
                {
                    r.quotaExceeded = true;
                    r.errorMessage = QStringLiteral("Weekly limit reached");
                }
                co_return r;
            }
        };

        MockQuotaAfterOneGen prefFaceGen;
        AbstractVideoGenerator::Recorder recPref(&prefFaceGen);

        const QDir faceDir(workDir.absoluteFilePath(QStringLiteral("project_pref_face")));
        faceDir.mkpath(QStringLiteral("."));
        World3d::World3dProductionWorkflow wfFace;
        wfFace.setProjectDir(faceDir.absolutePath());
        auto &fs = wfFace.mutableState();
        fs.config.idea = QStringLiteral("Preferred face generator test");
        fs.config.styleId = QStringLiteral("realistic");
        fs.config.threeDOnly = false;
        fs.config.humanValidate3dFirst = false;
        fs.config.useNativeFlowAudio = false;
        fs.config.videoGeneratorIds = {genGemini.getId()};
        fs.config.preferredFaceVideoGeneratorId = prefFaceGen.getId();
        fs.config.policyFallbackCliName.clear();
        World3d::World3dCharacter fc;
        fc.id = QStringLiteral("claire"); fc.name = QStringLiteral("Claire"); fc.gender = QStringLiteral("female");
        fs.characters << fc;
        World3d::assignLockedCharacterVoices(fs.characters);
        World3d::World3dLocation fl;
        fl.id = QStringLiteral("hall"); fl.name = QStringLiteral("Hall");
        fs.locations << fl;

        auto makeScene = [](const QString &id, const QString &type, const QString &line) {
            World3d::World3dScene sc;
            sc.sceneId = id;
            sc.partNumber = 1;
            sc.clipType = type;
            sc.targetDurationSec = 3.0;
            sc.locationId = QStringLiteral("hall");
            sc.characterIds = {QStringLiteral("claire")};
            sc.hasPeople = true;
            sc.speakerId = line.isEmpty() ? QString{} : QStringLiteral("claire");
            sc.dialogueText = line;
            sc.actionSummary = QStringLiteral("Claire holds calm eye contact");
            sc.visualDescription = QStringLiteral("Close portrait in hall");
            sc.videoPrompt = QStringLiteral("Close portrait in hall, subtle expression");
            return sc;
        };
        fs.scenes << makeScene(QStringLiteral("f_dial_1"), QStringLiteral("dialogue"), QStringLiteral("I know the truth."));
        fs.scenes << makeScene(QStringLiteral("f_emo_1"), QStringLiteral("silent_emotion"), {});
        fs.scenes << makeScene(QStringLiteral("f_emo_2"), QStringLiteral("silent_emotion"), {});
        fs.scenes << makeScene(QStringLiteral("f_emo_3"), QStringLiteral("silent_emotion"), {});

        const auto fStep6 = awaitW3d(wfFace.runStep6Render3dWorld(ctx));
        requireW3d(fStep6.ok, "Step 6 succeeded for preferred-face test");
        const auto fStep7 = awaitW3d(wfFace.runStep7To9StyledVideoAndQa(ctx));
        requireW3d(fStep7.ok, "Step 7-9 succeeded when preferred face generator hit quota on 2nd face clip");
        requireW3d(wfFace.state().scenes[0].usedVideoGeneratorId == genGemini.getId(),
                   "Dialogue clip did NOT waste preferred face-expression generator");
        requireW3d(wfFace.state().scenes[1].usedVideoGeneratorId == prefFaceGen.getId(),
                   "First silent_emotion clip used preferred face-expression generator");
        requireW3d(wfFace.state().scenes[2].usedVideoGeneratorId == genGemini.getId()
                   && wfFace.state().scenes[3].usedVideoGeneratorId == genGemini.getId(),
                   "Subsequent silent_emotion clips seamlessly skipped exhausted preferred generator");
        requireW3d(prefFaceGen.callCount == 2,
                   "Exhausted preferred face generator was NOT called again on 3rd face clip (callCount == 2)");

        // 10e. Policy-block fallback CLI rescues policy-blocked video AND blocked image regeneration
        class MockPolicyBlockingGen final : public AbstractVideoGenerator
        {
        public:
            mutable int callCount = 0;
            QString getId() const override { return QStringLiteral("mock-policy-blocker"); }
            QString getName() const override { return QStringLiteral("Mock Policy Blocker"); }
            int defaultUsageWeight() const override { return 0; }
            QCoro::Task<Result> generate(const QString &, const QStringList &,
                                         const QString &, const QVariantMap &) const override
            {
                co_await QCoro::sleepFor(std::chrono::milliseconds(5));
                ++callCount;
                Result r;
                r.rejected = true;
                r.errorMessage = QStringLiteral("Blocked due to content safety policy");
                co_return r;
            }
        };

        class MockPermissiveFallbackGen final : public AbstractVideoGenerator
        {
        public:
            mutable int callCount = 0;
            QString getId() const override { return QStringLiteral("mock-permissive-fb"); }
            QString getName() const override { return QStringLiteral("Mock Permissive Grok"); }
            int defaultUsageWeight() const override { return 0; }
            QCoro::Task<Result> generate(const QString &, const QStringList &,
                                         const QString &outputDir, const QVariantMap &) const override
            {
                co_await QCoro::sleepFor(std::chrono::milliseconds(5));
                ++callCount;
                QDir{}.mkpath(outputDir);
                const QString p = QDir(outputDir).absoluteFilePath(QStringLiteral("fb_rescued.mp4"));
                requireW3d(makeSolidTestMp4(p, 3.0, QStringLiteral("green")), "encode fb_rescued mp4");
                Result r;
                r.videoPath = p;
                r.promptSubmitted = true;
                co_return r;
            }
        };

        MockPolicyBlockingGen blockerGen;
        MockPermissiveFallbackGen fbGen;
        AbstractVideoGenerator::Recorder recBlk(&blockerGen);
        AbstractVideoGenerator::Recorder recFb(&fbGen);

        // Stub primary image CLI that refuses with policy error, while policyFallbackCli (cliGrokMock) writes the frame!
        const QString imgRefuseScript = workDir.absoluteFilePath(QStringLiteral("stub_img_refuse.py"));
        {
            QFile f(imgRefuseScript);
            requireW3d(f.open(QIODevice::WriteOnly), "write stub_img_refuse.py");
            const QByteArray py = "import sys\nprint('Blocked due to content safety policy', file=sys.stderr)\nsys.exit(1)\n";
            requireW3d(f.write(py) == py.size(), "write stub_img_refuse bytes");
        }
        NamedStubCli cliRefusingImg(QStringLiteral("Refusing Image CLI"), imgRefuseScript, true);

        const QDir polDir(workDir.absoluteFilePath(QStringLiteral("project_policy_fallback")));
        polDir.mkpath(QStringLiteral("."));
        World3d::World3dProductionWorkflow wfPol;
        wfPol.setProjectDir(polDir.absolutePath());
        auto &ps = wfPol.mutableState();
        ps.config.idea = QStringLiteral("Policy fallback test");
        ps.config.styleId = QStringLiteral("realistic");
        ps.config.threeDOnly = false;
        ps.config.humanValidate3dFirst = false;
        ps.config.useNativeFlowAudio = false;
        ps.config.videoGeneratorIds = {blockerGen.getId()};
        ps.config.preferredFaceVideoGeneratorId.clear();
        ps.config.policyFallbackCliName = QStringLiteral("Grok");
        ps.config.imageRetryLimit = 1;
        ps.config.videoRetryLimit = 3;
        ps.config.policyFallbackAfterAttempts = 2;
        ps.characters << fc;
        ps.locations << fl;
        ps.scenes << makeScene(QStringLiteral("pol_scene_1"), QStringLiteral("dialogue"), QStringLiteral("Read this letter aloud."));

        World3d::World3dProductionWorkflow::RunContext polCtx = ctx;
        polCtx.imageRegenCli = &cliRefusingImg;
        polCtx.policyFallbackCli = &cliGrokMock;
        polCtx.policyFallbackVideoGeneratorOverride = &fbGen;
        polCtx.enableGeminiWebImageFallback = false;

        const auto polStep6 = awaitW3d(wfPol.runStep6Render3dWorld(polCtx));
        requireW3d(polStep6.ok, "Step 6 succeeded for policy-fallback test");
        const auto polStep7 = awaitW3d(wfPol.runStep7To9StyledVideoAndQa(polCtx));
        requireW3d(polStep7.ok, "Step 7-9 rescued policy-blocked image & video via permissive fallback CLI");
        requireW3d(blockerGen.callCount == 2,
                   "Primary generator tried exactly policyFallbackAfterAttempts (2) times before fallback rescued clip");
        requireW3d(fbGen.callCount == 1,
                   "Permissive policy-fallback generator ran exactly 1 rescue attempt");
        requireW3d(wfPol.state().scenes[0].state == QLatin1String("APPROVED")
                   && wfPol.state().scenes[0].usedVideoGeneratorId == fbGen.getId()
                   && QFileInfo::exists(wfPol.state().scenes[0].styledStartImagePath),
                   "Policy-blocked scene salvaged both styled image and video clip and reached APPROVED");

        // 10f. Verify landscape (16:9) backend video clips are auto center-cropped to 9:16 portrait (720x1280, zero black letterbox bars!)
        class MockLandscapeGen final : public AbstractVideoGenerator
        {
        public:
            QString getId() const override { return QStringLiteral("mock-landscape-16x9"); }
            QString getName() const override { return QStringLiteral("Mock Landscape 16:9"); }
            int defaultUsageWeight() const override { return 0; }
            QCoro::Task<Result> generate(const QString &, const QStringList &,
                                         const QString &outputDir, const QVariantMap &) const override
            {
                co_await QCoro::sleepFor(std::chrono::milliseconds(5));
                QDir{}.mkpath(outputDir);
                const QString p = QDir(outputDir).absoluteFilePath(QStringLiteral("landscape_clip.mp4"));
                const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
                QProcess proc;
                proc.start(ffmpeg, {
                    QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"),
                    QStringLiteral("-f"), QStringLiteral("lavfi"),
                    QStringLiteral("-i"), QStringLiteral("color=c=blue:s=320x180:d=2.2:r=15"),
                    QStringLiteral("-c:v"), QStringLiteral("libx264"), QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
                    p
                });
                requireW3d(proc.waitForFinished(15000) && proc.exitCode() == 0 && QFileInfo::exists(p),
                           "encode 16:9 landscape test clip");
                Result r;
                r.videoPath = p;
                r.promptSubmitted = true;
                co_return r;
            }
        };
        MockLandscapeGen landGen;
        AbstractVideoGenerator::Recorder recLand(&landGen);
        const QDir landDir(workDir.absoluteFilePath(QStringLiteral("project_landscape_crop")));
        landDir.mkpath(QStringLiteral("."));
        World3d::World3dProductionWorkflow wfLand;
        wfLand.setProjectDir(landDir.absolutePath());
        auto &ls = wfLand.mutableState();
        ls.config.idea = QStringLiteral("Anti-letterbox landscape crop test");
        ls.config.styleId = QStringLiteral("realistic");
        ls.config.threeDOnly = false;
        ls.config.humanValidate3dFirst = false;
        ls.config.useNativeFlowAudio = false;
        ls.config.videoGeneratorIds = {landGen.getId()};
        ls.config.preferredFaceVideoGeneratorId.clear();
        ls.config.policyFallbackCliName.clear();
        ls.characters << fc;
        ls.locations << fl;
        ls.scenes << makeScene(QStringLiteral("land_s1"), QStringLiteral("silent_emotion"), {});
        requireW3d(awaitW3d(wfLand.runStep6Render3dWorld(ctx)).ok, "Step 6 ok for landscape test");
        requireW3d(awaitW3d(wfLand.runStep7To9StyledVideoAndQa(ctx)).ok, "Step 7 ok for landscape test");
        const auto landMeta = awaitW3d(VideoClipProcessing::probeMetadata(wfLand.state().scenes[0].finalClipPath));
        requireW3d(landMeta.width == 720 && landMeta.height == 1280,
                   "Landscape 16:9 clip auto center-cropped to full-bleed 720x1280 vertical portrait (no black bars)");

        // 11. Verify First-5-Second Intense Hook Optimization & Multi-Begin Review step
        {
            // 11a. Deterministic validator catches slow empty-room Shot 1 & sluggish >3.5s Shot 1
            World3d::World3dScene badEmpty;
            badEmpty.sceneId = QStringLiteral("s1");
            badEmpty.hasPeople = false;
            badEmpty.targetDurationSec = 3.8;
            World3d::World3dScene badLong;
            badLong.sceneId = QStringLiteral("s2");
            badLong.hasPeople = true;
            badLong.targetDurationSec = 8.0;
            requireW3d(World3d::validateOpeningFirst5Sec({badEmpty, badLong}).size() >= 2,
                       "validateOpeningFirst5Sec flags empty Shot 1 (no people) and >3.5s Shot 1");

            World3d::World3dScene good1;
            good1.sceneId = QStringLiteral("g1");
            good1.hasPeople = true;
            good1.targetDurationSec = 2.4;
            good1.actionSummary = QStringLiteral("Claire confronts Victor calmly");
            World3d::World3dScene good2;
            good2.sceneId = QStringLiteral("g2");
            good2.hasPeople = true;
            good2.targetDurationSec = 2.4;
            good2.actionSummary = QStringLiteral("Victor freezes in silent shock");
            requireW3d(World3d::validateOpeningFirst5Sec({good1, good2}).isEmpty(),
                       "validateOpeningFirst5Sec passes snappy 2-shot human opening inside 0-5s");

            // 11b. End-to-end First-5-Second Hook Doctor replaces boring empty podium Shot 1 + 8s monologue
            const QDir hookDir(workDir.absoluteFilePath(QStringLiteral("project_hook_5s")));
            hookDir.mkpath(QStringLiteral("."));
            World3d::World3dProductionWorkflow wfHook;
            wfHook.setProjectDir(hookDir.absolutePath());
            auto &hs = wfHook.mutableState();
            hs.config.idea = QStringLiteral("Public betrayal turned courtroom comeback");
            hs.config.numberOfBegins = 2;
            hs.config.minSecBegin = 10;
            hs.config.styleId = QStringLiteral("realistic");
            hs.config.threeDOnly = true;
            World3d::World3dCharacter h1; h1.id = QStringLiteral("claire"); h1.name = QStringLiteral("Claire"); h1.gender = QStringLiteral("female");
            World3d::World3dCharacter h2; h2.id = QStringLiteral("victor"); h2.name = QStringLiteral("Victor"); h2.gender = QStringLiteral("male");
            hs.characters << h1 << h2;
            World3d::assignLockedCharacterVoices(hs.characters);
            World3d::World3dLocation hloc; hloc.id = QStringLiteral("gala"); hloc.name = QStringLiteral("Gala Hall");
            hs.locations << hloc;

            World3d::World3dScene slowEmpty;
            slowEmpty.sceneId = QStringLiteral("orig_01"); slowEmpty.partNumber = 1;
            slowEmpty.clipType = QStringLiteral("env_product"); slowEmpty.hasPeople = false;
            slowEmpty.targetDurationSec = 3.8; slowEmpty.locationId = QStringLiteral("gala");
            slowEmpty.actionSummary = QStringLiteral("Empty podium microphones");
            World3d::World3dScene slowMono;
            slowMono.sceneId = QStringLiteral("orig_02"); slowMono.partNumber = 1;
            slowMono.clipType = QStringLiteral("dialogue"); slowMono.hasPeople = true;
            slowMono.targetDurationSec = 8.0; slowMono.locationId = QStringLiteral("gala");
            slowMono.characterIds = {QStringLiteral("victor"), QStringLiteral("claire")};
            slowMono.speakerId = QStringLiteral("victor");
            slowMono.dialogueText = QStringLiteral("Long slow opening speech.");
            slowMono.actionSummary = QStringLiteral("Victor speaks slowly");
            World3d::World3dScene sharedCont;
            sharedCont.sceneId = QStringLiteral("orig_03_shared"); sharedCont.partNumber = 1;
            sharedCont.clipType = QStringLiteral("dialogue"); sharedCont.hasPeople = true;
            sharedCont.targetDurationSec = 3.5; sharedCont.locationId = QStringLiteral("gala");
            sharedCont.characterIds = {QStringLiteral("claire")};
            sharedCont.speakerId = QStringLiteral("claire");
            sharedCont.dialogueText = QStringLiteral("Shared continuation stays untouched.");
            sharedCont.actionSummary = QStringLiteral("Claire turns calmly");
            hs.scenes << slowEmpty << slowMono << sharedCont;

            const auto hookRes = awaitW3d(wfHook.runOpeningHookOptimization(ctx));
            requireW3d(hookRes.ok && wfHook.state().openingHooksOptimized,
                       "runOpeningHookOptimization succeeded and marked openingHooksOptimized=true");
            requireW3d(World3d::validateOpeningFirst5Sec(wfHook.state().scenes).isEmpty(),
                       "Optimized Begin 1 opening passes all First-5-Seconds scroll-stop rules");
            requireW3d(wfHook.state().scenes.last().sceneId == QStringLiteral("orig_03_shared"),
                       "Shared continuation scene preserved intact after opening hook rewrite");

            const auto bvRes = awaitW3d(wfHook.generateBeginVariants(ctx));
            requireW3d(bvRes.ok && wfHook.state().beginVariants.size() == 2,
                       "generateBeginVariants built and reviewed 2 intense opening variants");
            for (const auto &bv : wfHook.state().beginVariants)
            {
                requireW3d(World3d::validateOpeningFirst5Sec(bv.scenes).isEmpty(),
                           "Every Begin variant passes First-5-Seconds intensity rules (human Shot 1, <=3.5s, 2+ beats in 0-5s)");
                requireW3d(bv.totalDurationSec() > 10.0,
                           "Every Begin variant exceeds minSecBegin strictly with complete scenes");
            }
        }

        // 12. Verify assembleApprovedSoFar merges ONLY contiguous approved clips + empty 78-byte music WAV never hangs ffmpeg
        {
            const QDir apDir(workDir.absoluteFilePath(QStringLiteral("project_approved_so_far")));
            apDir.mkpath(QStringLiteral("."));
            const QString clipA = apDir.absoluteFilePath(QStringLiteral("a.mp4"));
            const QString clipB = apDir.absoluteFilePath(QStringLiteral("b.mp4"));
            const QString clipC = apDir.absoluteFilePath(QStringLiteral("c.mp4"));
            requireW3d(makeSolidTestMp4(clipA, 1.5, QStringLiteral("navy"))
                       && makeSolidTestMp4(clipB, 1.5, QStringLiteral("teal"))
                       && makeSolidTestMp4(clipC, 1.5, QStringLiteral("orange")),
                       "encode approved-so-far sample clips");

            // Guard test: 78-byte empty WAV header must be skipped cleanly instead of hanging ffmpeg -stream_loop -1
            const QString tinyWav = apDir.absoluteFilePath(QStringLiteral("empty_78b.wav"));
            {
                QFile tf(tinyWav);
                requireW3d(tf.open(QIODevice::WriteOnly), "write tiny 78-byte wav");
                tf.write(QByteArray(78, '\0'));
            }
            UpgradeOverlayComposer::ComposeRequest creq;
            creq.inputVideoPath = clipA;
            creq.outputVideoPath = apDir.absoluteFilePath(QStringLiteral("composed_safe.mp4"));
            creq.musicAudioPath = tinyWav;
            const auto cres = awaitW3d(UpgradeOverlayComposer::compose(creq));
            requireW3d(cres.error.isEmpty() && QFileInfo::exists(cres.outputPath),
                       "Empty 78-byte music WAV skipped cleanly without hanging ffmpeg");

            World3d::World3dProductionWorkflow wfAp;
            wfAp.setProjectDir(apDir.absolutePath());
            auto &as = wfAp.mutableState();
            World3d::World3dScene s1; s1.sceneId = QStringLiteral("s1"); s1.partNumber = 1; s1.state = QStringLiteral("APPROVED"); s1.finalClipPath = clipA; s1.actualDurationSec = 1.5;
            World3d::World3dScene s2; s2.sceneId = QStringLiteral("s2"); s2.partNumber = 1; s2.state = QStringLiteral("APPROVED"); s2.finalClipPath = clipB; s2.actualDurationSec = 1.5;
            World3d::World3dScene s3; s3.sceneId = QStringLiteral("s3"); s3.partNumber = 1; s3.state = QStringLiteral("3D_READY"); s3.voiced3dClipPath = clipC; s3.actualDurationSec = 1.5;
            as.scenes << s1 << s2 << s3;

            const auto apRes = awaitW3d(wfAp.assembleApprovedSoFar(1));
            requireW3d(apRes.ok && QFileInfo::exists(apRes.outputPath),
                       "assembleApprovedSoFar merged contiguous approved prefix cleanly");
            const double apDur = awaitW3d(VideoClipProcessing::durationSeconds(apRes.outputPath));
            requireW3d(apDur >= 2.7 && apDur <= 3.4,
                       "assembleApprovedSoFar included ONLY the 2 approved clips (~3.0s) and excluded unapproved s3");
            requireW3d(wfAp.state().assembledVideoPath.isEmpty(),
                       "assembleApprovedSoFar did not mutate workflow assembledVideoPath");
        }

        // 13. Verify quota reset parsing, router auto-reenable, Gemini Web Ultra image failover, duplicate-ID fix & auto-wait resume
        {
            // 13a. Grok `usage` Next reset parser (+ Dec->Jan year rollover)
            const QDateTime fakeNow(QDate(2026, 12, 23), QTime(16, 10, 0), QTimeZone::utc());
            const QDateTime grokReset = VideoGeneratorGrok::parseUsageResetTime(
                QStringLiteral("Plan: Premium\nWeekly limit: 100%\nNext reset: December 30, 11:25\n"),
                fakeNow);
            requireW3d(grokReset.isValid() && grokReset.date() == QDate(2026, 12, 30)
                       && grokReset.time() == QTime(11, 25, 0),
                       "VideoGeneratorGrok::parseUsageResetTime parses Next reset timestamp");

            const QDateTime dec31(QDate(2026, 12, 31), QTime(22, 0, 0), QTimeZone::utc());
            const QDateTime janReset = VideoGeneratorGrok::parseUsageResetTime(
                QStringLiteral("Next reset: January 2, 09:00"), dec31);
            requireW3d(janReset.isValid() && janReset.date() == QDate(2027, 1, 2),
                       "VideoGeneratorGrok::parseUsageResetTime rolls over Dec -> Jan cleanly");

            // 13b. VideoGeneratorRouter reset tracking + automatic mid-run recovery
            VideoGeneratorRouter rReset = VideoGeneratorRouter::alternating({genGemini.getId(), genFlow.getId()});
            const QDateTime t0 = QDateTime::currentDateTimeUtc();
            rReset.markQuotaExceeded(genGemini.getId(), t0.addSecs(120));
            rReset.markQuotaExceeded(genFlow.getId(), t0.addSecs(600));
            requireW3d(!rReset.hasAvailable(t0), "Router reports unavailable while both generators are before reset");
            QString earliestId;
            const QDateTime earliest = rReset.earliestResetAt(&earliestId);
            requireW3d(earliestId == genGemini.getId() && earliest == t0.addSecs(120),
                       "Router reports earliest reset generator and timestamp accurately");
            requireW3d(rReset.hasAvailable(t0.addSecs(125)), "Router detects availability after earliest reset passes");
            const QStringList rec = rReset.refreshAvailable(t0.addSecs(125));
            requireW3d(rec == QStringList{genGemini.getId()} && !rReset.isExhausted(genGemini.getId())
                       && rReset.isExhausted(genFlow.getId()),
                       "Router refreshAvailable re-enables ONLY the reset generator");

            // 13c. ImageGeneratorGeminiWeb registered with cbettingerpro@gmail.com + Ultra defaults
            AbstractImageGenerator *regWebImg = AbstractImageGenerator::ALL_IMAGE_GENERATORS().value(
                ImageGeneratorGeminiWeb::GENERATOR_ID);
            requireW3d(regWebImg != nullptr, "ImageGeneratorGeminiWeb registered in ALL_IMAGE_GENERATORS");
            bool foundEmailDefault = false;
            bool foundUltraDefault = false;
            for (const auto &sp : regWebImg->availableSettings())
            {
                if (sp.key == QLatin1String("accountEmail")
                    && sp.defaultValue.toString() == QLatin1String("cbettingerpro@gmail.com"))
                {
                    foundEmailDefault = true;
                }
                if (sp.key == QLatin1String("requireUltra") && sp.defaultValue.toBool())
                {
                    foundUltraDefault = true;
                }
            }
            requireW3d(foundEmailDefault && foundUltraDefault,
                       "ImageGeneratorGeminiWeb defaults to cbettingerpro@gmail.com with requireUltra=true");

            // 13d. Duplicate-ID guard in runOpeningHookOptimization (expanding 3 -> 4 scenes before scene_004)
            const QDir dupDir(workDir.absoluteFilePath(QStringLiteral("project_no_dup_id")));
            dupDir.mkpath(QStringLiteral("."));
            World3d::World3dProductionWorkflow wfDup;
            wfDup.setProjectDir(dupDir.absolutePath());
            auto &ds = wfDup.mutableState();
            ds.config.idea = QStringLiteral("Duplicate ID regression check");
            ds.config.numberOfBegins = 2;
            ds.config.minSecBegin = 10;
            ds.characters << fc;
            ds.locations << fl;
            World3d::World3dScene ds1 = makeScene(QStringLiteral("scene_001"), QStringLiteral("env_product"), {});
            ds1.hasPeople = false; ds1.targetDurationSec = 4.0;
            World3d::World3dScene ds2 = makeScene(QStringLiteral("scene_002"), QStringLiteral("dialogue"), QStringLiteral("Wait."));
            ds2.targetDurationSec = 4.0;
            World3d::World3dScene ds3 = makeScene(QStringLiteral("scene_003"), QStringLiteral("silent_emotion"), {});
            ds3.targetDurationSec = 3.0;
            World3d::World3dScene ds4 = makeScene(QStringLiteral("scene_004"), QStringLiteral("silent_emotion"), {});
            ds4.targetDurationSec = 3.0;
            ds.scenes << ds1 << ds2 << ds3 << ds4;
            const auto dupRes = awaitW3d(wfDup.runOpeningHookOptimization(ctx));
            requireW3d(dupRes.ok, "runOpeningHookOptimization succeeded for duplicate-ID regression");
            QSet<QString> seenSceneIds;
            for (const auto &sc : wfDup.state().scenes)
            {
                requireW3d(!seenSceneIds.contains(sc.sceneId),
                           "runOpeningHookOptimization never produces duplicate sceneIds");
                seenSceneIds.insert(sc.sceneId);
            }
            requireW3d(seenSceneIds.contains(QStringLiteral("scene_004")),
                       "Continuation scene_004 kept intact without colliding with expanded opening");

            // 13e. Image 503/quota failover to Gemini Web Ultra (cbettingerpro@gmail.com) + video all-exhausted auto-wait-and-resume!
            class MockGeminiWebImgGen final : public AbstractImageGenerator
            {
            public:
                mutable int callCount = 0;
                mutable QString seenEmail;
                mutable bool seenRequireUltra = false;
                QString getId() const override { return QStringLiteral("mock-gemini-web-ultra"); }
                QString getName() const override { return QStringLiteral("Mock Gemini Web Ultra"); }
                QCoro::Task<Result> generate(const QString &, const QStringList &refs, int,
                                             const QString &outputDir, const QVariantMap &settings,
                                             AbstractCli *,
                                             const std::function<void(const QString &)> &,
                                             const std::function<void(const QString &)> &) const override
                {
                    co_await QCoro::sleepFor(std::chrono::milliseconds(5));
                    ++callCount;
                    seenEmail = settings.value(QStringLiteral("accountEmail")).toString();
                    seenRequireUltra = settings.value(QStringLiteral("requireUltra")).toBool();
                    Result r;
                    QDir(outputDir).mkpath(QStringLiteral("."));
                    const QString fn = settings.value(QStringLiteral("outputFileName"), QStringLiteral("image.png")).toString();
                    const QString out = QDir(outputDir).absoluteFilePath(fn);
                    if (!refs.isEmpty() && QFileInfo::exists(refs.first()))
                    {
                        QFile::remove(out);
                        QFile::copy(refs.first(), out);
                    }
                    else
                    {
                        QImage img(720, 1280, QImage::Format_RGB32);
                        img.fill(Qt::darkBlue);
                        img.save(out);
                    }
                    r.imagePaths << out;
                    co_return r;
                }
            };

            class MockResettingVideoGen final : public AbstractVideoGenerator
            {
            public:
                mutable int callCount = 0;
                QString getId() const override { return QStringLiteral("mock-resetting-vid"); }
                QString getName() const override { return QStringLiteral("Mock Resetting Video"); }
                int defaultUsageWeight() const override { return 0; }
                QCoro::Task<Result> generate(const QString &, const QStringList &,
                                             const QString &outputDir, const QVariantMap &) const override
                {
                    co_await QCoro::sleepFor(std::chrono::milliseconds(5));
                    ++callCount;
                    Result r;
                    if (callCount == 1)
                    {
                        r.quotaExceeded = true;
                        r.retryable = false;
                        r.retryAfterSec = 2;
                        r.quotaResetAtIso = QDateTime::currentDateTimeUtc().addSecs(2).toString(Qt::ISODate);
                        r.errorMessage = QStringLiteral("Mock daily quota reached; resets in 2s");
                        co_return r;
                    }
                    QDir{}.mkpath(outputDir);
                    const QString p = QDir(outputDir).absoluteFilePath(QStringLiteral("resumed_clip.mp4"));
                    requireW3d(makeSolidTestMp4(p, 2.5, QStringLiteral("green")), "encode resumed_clip mp4");
                    r.videoPath = p;
                    r.promptSubmitted = true;
                    co_return r;
                }
            };

            const QString img503Script = workDir.absoluteFilePath(QStringLiteral("stub_img_503.py"));
            {
                QFile f(img503Script);
                requireW3d(f.open(QIODevice::WriteOnly), "write stub_img_503.py");
                const QByteArray py = "import sys\nprint('UNAVAILABLE (code 503): No capacity available for model gemini-nano-banana-3', file=sys.stderr)\nsys.exit(1)\n";
                requireW3d(f.write(py) == py.size(), "write stub_img_503 bytes");
            }
            NamedStubCli cliImg503(QStringLiteral("503 Image CLI"), img503Script, true);
            MockGeminiWebImgGen mockWebImg;
            MockResettingVideoGen mockResetVid;
            AbstractVideoGenerator::Recorder recResetVid(&mockResetVid);

            const QDir autoDir(workDir.absoluteFilePath(QStringLiteral("project_auto_resume")));
            autoDir.mkpath(QStringLiteral("."));
            World3d::World3dProductionWorkflow wfAuto;
            wfAuto.setProjectDir(autoDir.absolutePath());
            auto &ars = wfAuto.mutableState();
            ars.config.idea = QStringLiteral("Auto resume & Gemini Web Ultra image failover test");
            ars.config.styleId = QStringLiteral("realistic");
            ars.config.threeDOnly = false;
            ars.config.humanValidate3dFirst = false;
            ars.config.imageRetryLimit = 2;
            ars.config.useNativeFlowAudio = false;
            ars.config.videoGeneratorIds = {mockResetVid.getId()};
            ars.config.preferredFaceVideoGeneratorId.clear();
            ars.config.policyFallbackCliName.clear();
            ars.characters << fc;
            ars.locations << fl;
            ars.scenes << makeScene(QStringLiteral("ar_s1"), QStringLiteral("dialogue"), QStringLiteral("We continue right on time."));

            World3d::World3dProductionWorkflow::RunContext autoCtx = ctx;
            autoCtx.imageRegenCli = &cliImg503;
            autoCtx.policyFallbackCli = nullptr;
            autoCtx.enableGeminiWebImageFallback = true;
            autoCtx.geminiWebImageGeneratorOverride = &mockWebImg;
            autoCtx.capacityBackoffBaseSec = 0; // fast test
            autoCtx.quotaResetBufferSec = 0;    // fast test
            autoCtx.maxQuotaAutoWaitSec = 30;

            requireW3d(awaitW3d(wfAuto.runStep6Render3dWorld(autoCtx)).ok, "Step 6 ok for auto-resume test");
            const auto autoRes = awaitW3d(wfAuto.runStep7To9StyledVideoAndQa(autoCtx));
            requireW3d(autoRes.ok, "Step 7-9 auto-waited for 2s quota reset and resumed cleanly!");
            requireW3d(mockWebImg.callCount == 1
                       && mockWebImg.seenEmail == QLatin1String("cbettingerpro@gmail.com")
                       && mockWebImg.seenRequireUltra,
                       "Image 503 failover invoked Gemini Web Ultra (cbettingerpro@gmail.com, requireUltra=true)");
            requireW3d(mockResetVid.callCount == 2
                       && wfAuto.state().scenes[0].state == QLatin1String("APPROVED"),
                       "All-exhausted video generator waited for reset timestamp and succeeded on 2nd call");

            // 13f. Verify Add Subtitles option defaults ON, persists in JSON, and checkbox defaults checked
            World3d::World3dConfig defCfg;
            requireW3d(defCfg.addSubtitles == true, "World3dConfig::addSubtitles defaults to true");
            defCfg.addSubtitles = false;
            const auto rtCfg = World3d::World3dConfig::fromJson(defCfg.toJson());
            requireW3d(rtCfg.addSubtitles == false, "World3dConfig::addSubtitles persists false in JSON");
            const auto legacyCfg = World3d::World3dConfig::fromJson(QJsonObject{});
            requireW3d(legacyCfg.addSubtitles == true, "Legacy manifest without addSubtitles defaults to true");

            WidgetWorld3dStudio subStudio({}, nullptr, nullptr, workDir.absolutePath(), nullptr);
            auto *chkSubs = subStudio.findChild<QCheckBox *>(QStringLiteral("checkWorld3dAddSubtitles"));
            requireW3d(chkSubs != nullptr && chkSubs->isChecked(),
                       "WidgetWorld3dStudio has 'Add subtitles' checkbox checked by default");
            auto *lblApprovedDur = subStudio.findChild<QLabel *>(QStringLiteral("labelWorld3dApprovedDuration"));
            requireW3d(lblApprovedDur != nullptr && lblApprovedDur->text().contains(QStringLiteral("Approved:")),
                       "WidgetWorld3dStudio displays green Approved clips & seconds counter");
        }

        // 14. Regression checks: honorific subtitle splitting, merge HD resolution preservation,
        //     cool/warm per-location lighting, wide-shot listener presence, per-scene props & chair state.
        {
            // 14a. Subtitle chunking never breaks on honorific periods (Mrs., Mr., Dr.)
            const QStringList sub1 = World3d::splitSubtitleChunks(
                QStringLiteral("Actually, Mrs. Bell, I'll be questioning Mr. Gray."));
            requireW3d(!sub1.isEmpty(), "splitSubtitleChunks produced non-empty cues");
            for (const QString &ch : sub1)
            {
                requireW3d(!ch.endsWith(QStringLiteral("Mrs.")) && !ch.endsWith(QStringLiteral("Mr.")),
                           "Subtitle chunk never strands an honorific at the end of a cue");
            }
            const QStringList sub2 = World3d::splitSubtitleChunks(
                QStringLiteral("Let me handle this, Mrs. Bell. I'll get you a quiet check."));
            bool keptMrsBellTogether = false;
            for (const QString &ch : sub2)
            {
                if (ch.contains(QStringLiteral("Mrs. Bell.")))
                {
                    keptMrsBellTogether = true;
                }
            }
            requireW3d(keptMrsBellTogether, "Subtitle chunk keeps 'Mrs. Bell.' together in one cue");

            // 14b. VideoClipProcessing::merge preserves 720x1280 when clip 0 is 360x640
            const QDir resDir(workDir.absoluteFilePath(QStringLiteral("merge_res_check")));
            resDir.mkpath(QStringLiteral("."));
            const QString clip360 = resDir.absoluteFilePath(QStringLiteral("c360.mp4"));
            const QString clip720 = resDir.absoluteFilePath(QStringLiteral("c720.mp4"));
            const QString mergedHd = resDir.absoluteFilePath(QStringLiteral("merged_hd.mp4"));
            const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
            auto makeSizedMp4 = [&](const QString &dst, int w, int h, const QString &col) {
                QProcess p;
                p.start(ffmpeg, {
                    QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"),
                    QStringLiteral("-f"), QStringLiteral("lavfi"),
                    QStringLiteral("-i"), QStringLiteral("color=c=%1:s=%2x%3:d=1.0:r=15").arg(col).arg(w).arg(h),
                    QStringLiteral("-c:v"), QStringLiteral("libx264"), QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
                    dst
                });
                return p.waitForFinished(15000) && p.exitCode() == 0 && QFileInfo::exists(dst);
            };
            requireW3d(makeSizedMp4(clip360, 360, 640, QStringLiteral("navy"))
                       && makeSizedMp4(clip720, 720, 1280, QStringLiteral("teal")),
                       "create 360x640 and 720x1280 merge fixture clips");
            const auto mergeHdRes = awaitW3d(VideoClipProcessing::merge({clip360, clip720}, mergedHd));
            requireW3d(mergeHdRes.error.isEmpty() && QFileInfo::exists(mergedHd), "merge 360+720 clips succeeded");
            const auto mergedMeta = awaitW3d(VideoClipProcessing::probeMetadata(mergedHd));
            requireW3d(mergedMeta.width == 720 && mergedMeta.height == 1280,
                       "VideoClipProcessing::merge keeps highest matching resolution (720x1280) even when clip 0 is 360x640");

            // 14c. World3dStage: cool lighting mood isolation, wide-shot listener inclusion, per-scene props, chair pull-out
            World3d::World3dProductionState stageSt;
            stageSt.world3dSceneSpec.insert(
                QStringLiteral("lightingStyle"),
                QStringLiteral("cool overcast daylight in the firm shifting to warm golden sunbeams in the epilogue"));
            World3d::World3dCharacter cVic; cVic.id = QStringLiteral("vic"); cVic.name = QStringLiteral("Vic"); cVic.gender = QStringLiteral("male");
            World3d::World3dCharacter cLena; cLena.id = QStringLiteral("lena"); cLena.name = QStringLiteral("Lena"); cLena.gender = QStringLiteral("female");
            World3d::World3dCharacter cDot; cDot.id = QStringLiteral("dot"); cDot.name = QStringLiteral("Dot"); cDot.gender = QStringLiteral("female");
            stageSt.characters << cVic << cLena << cDot;

            World3d::World3dLocation confLoc;
            confLoc.id = QStringLiteral("firm_conference_room");
            confLoc.name = QStringLiteral("Law Firm Conference Room");
            confLoc.description = QStringLiteral("Glass-walled corporate conference room with walnut table.");
            confLoc.lightingMood = QStringLiteral("cool overcast daylight");
            stageSt.locations << confLoc;

            World3d::World3dScene scWide;
            scWide.sceneId = QStringLiteral("s_wide");
            scWide.locationId = confLoc.id;
            scWide.hasPeople = true;
            scWide.characterIds = {QStringLiteral("vic"), QStringLiteral("lena")};
            scWide.speakerId = QStringLiteral("vic");
            scWide.listenerId = QStringLiteral("dot");
            scWide.cameraShot = QStringLiteral("Low-angle medium two-shot favoring Vic with Lena");
            scWide.actionSummary = QStringLiteral("Vic cuts in toward Dot while Lena stands rigid.");

            World3d::World3dScene scDeskPhone;
            scDeskPhone.sceneId = QStringLiteral("s_deskphone");
            scDeskPhone.locationId = confLoc.id;
            scDeskPhone.clipType = QStringLiteral("env_product");
            scDeskPhone.hasPeople = false;
            scDeskPhone.actionSummary = QStringLiteral("Close-up of Lena's folder beside the sleek black conference table telephone.");
            scDeskPhone.visualDescription = QStringLiteral("Matte-black conference telephone keypad on walnut wood.");

            World3d::World3dScene scIdlePhone;
            scIdlePhone.sceneId = QStringLiteral("s_idlephone");
            scIdlePhone.locationId = confLoc.id;
            scIdlePhone.clipType = QStringLiteral("env_product");
            scIdlePhone.hasPeople = false;
            scIdlePhone.actionSummary = QStringLiteral("Smartphone rests quietly beside the folder.");
            scIdlePhone.visualDescription = QStringLiteral("Dark smartphone on the walnut table.");

            World3d::World3dScene scNewspaper;
            scNewspaper.sceneId = QStringLiteral("s_news");
            scNewspaper.locationId = confLoc.id;
            scNewspaper.clipType = QStringLiteral("env_product");
            scNewspaper.hasPeople = false;
            scNewspaper.actionSummary = QStringLiteral("Overhead insert of unfolded newspaper revealing headline 'Nurse silenced thirty-one emergency calls while resident lay dying.'");

            World3d::World3dScene scPullChair;
            scPullChair.sceneId = QStringLiteral("s_chair_pull");
            scPullChair.locationId = confLoc.id;
            scPullChair.hasPeople = true;
            scPullChair.characterIds = {QStringLiteral("dot"), QStringLiteral("lena")};
            scPullChair.actionSummary = QStringLiteral("Dot reaches over and smoothly pulls out the empty black leather executive chair beside her.");

            World3d::World3dScene scAfterChair;
            scAfterChair.sceneId = QStringLiteral("s_after_chair");
            scAfterChair.locationId = confLoc.id;
            scAfterChair.clipType = QStringLiteral("env_product");
            scAfterChair.hasPeople = false;
            scAfterChair.actionSummary = QStringLiteral("Low-angle floor detail of shoes next to the pulled-out executive chair base.");

            stageSt.scenes << scWide << scDeskPhone << scIdlePhone << scNewspaper << scPullChair << scAfterChair;
            World3d::prepareStage(stageSt);

            const QJsonObject wideShot = World3d::stageShot(stageSt, scWide);
            requireW3d(!wideShot["set"].toObject()["warm"].toBool(true),
                       "Cool overcast conference room stays warm=false despite warm epilogue in global lightingStyle");
            requireW3d(wideShot["set"].toObject()["conference"].toBool(false),
                       "Conference room set sets conference=true");
            QStringList wideActors;
            for (const auto &av : wideShot["characters"].toArray())
                wideActors << av.toObject()["id"].toString();
            requireW3d(wideActors.contains(QStringLiteral("dot")),
                       "Wide/two-shot includes addressed listenerId ('dot') so speaker never lectures an empty floor mark");

            const QJsonObject deskShot = World3d::stageShot(stageSt, scDeskPhone);
            requireW3d(deskShot["shot"].toObject()["detail"].toString() == QLatin1String("desk_phone")
                       && !deskShot["shot"].toObject()["activeCall"].toBool(true),
                       "Conference desk telephone insert selects desk_phone with activeCall=false");

            const QJsonObject idleShot = World3d::stageShot(stageSt, scIdlePhone);
            requireW3d(idleShot["shot"].toObject()["detail"].toString() == QLatin1String("phone")
                       && !idleShot["shot"].toObject()["activeCall"].toBool(true),
                       "Idle smartphone insert keeps activeCall=false so stale CALLING screens never reappear");

            const QJsonObject newsShot = World3d::stageShot(stageSt, scNewspaper);
            requireW3d(newsShot["shot"].toObject()["detail"].toString() == QLatin1String("newspaper")
                       && newsShot["shot"].toObject()["newspaperHeadline"].toString().contains(QStringLiteral("thirty-one")),
                       "Newspaper insert selects newspaper detail and extracts quoted headline");

            const QJsonObject pullShot = World3d::stageShot(stageSt, scPullChair);
            const QJsonObject afterShot = World3d::stageShot(stageSt, scAfterChair);
            requireW3d(pullShot["shot"].toObject()["pullChairNow"].toBool(false)
                       && afterShot["set"].toObject()["chairPulledOut"].toBool(false)
                       && afterShot["shot"].toObject()["detail"].toString() == QLatin1String("chair"),
                       "Pulling out a chair animates on the pull shot and persists chairPulledOut on following shots");

            // 14d. Learning journal classification for new QA continuity categories
            requireW3d(World3d::World3dLearningJournal::classifyFailure(QStringLiteral("OTS foreground clone with wrong gender"))
                       == QLatin1String("anatomy_or_identity"),
                       "Learning journal classifies OTS clone under anatomy_or_identity");
            requireW3d(World3d::World3dLearningJournal::classifyFailure(QStringLiteral("Speaker talks to empty wall with missing chair"))
                       == QLatin1String("staging_or_action_missing"),
                       "Learning journal classifies empty wall / missing chair under staging_or_action_missing");
            requireW3d(World3d::World3dLearningJournal::classifyFailure(QStringLiteral("Phone shows stale screen text and spoiler"))
                       == QLatin1String("text_artifact"),
                       "Learning journal classifies stale screen / spoiler under text_artifact");

            // 14e. Spaceship set priority + 4-actor spatial continuity + accurate walker/entrance + safe inserts
            {
                World3d::World3dProductionState spState;
                spState.world3dSceneSpec.insert(
                    QStringLiteral("layouts"),
                    QJsonObject{{QStringLiteral("obs_deck"), QJsonObject{{QStringLiteral("type"), QStringLiteral("hall")}}}});
                World3d::World3dLocation deck;
                deck.id = QStringLiteral("obs_deck");
                deck.name = QStringLiteral("Starliner Aurelia Observation Deck");
                deck.description = QStringLiteral("Futuristic spaceship observation deck with panoramic deep-space viewport and hovering robot servants.");
                spState.locations << deck;

                World3d::World3dCharacter chMara; chMara.id = QStringLiteral("mara"); chMara.name = QStringLiteral("Mara Vale"); chMara.gender = QStringLiteral("female");
                World3d::World3dCharacter chOfficer; chOfficer.id = QStringLiteral("officer"); chOfficer.name = QStringLiteral("Officer Vance"); chOfficer.gender = QStringLiteral("male");
                World3d::World3dCharacter chSterling; chSterling.id = QStringLiteral("sterling"); chSterling.name = QStringLiteral("Mr. Sterling"); chSterling.gender = QStringLiteral("male");
                World3d::World3dCharacter chSec; chSec.id = QStringLiteral("security"); chSec.name = QStringLiteral("Deck Security Officer"); chSec.gender = QStringLiteral("male");
                spState.characters << chMara << chOfficer << chSterling << chSec;

                auto mk = [&](const QString &id, bool people, const QString &spk, const QString &lst,
                              const QStringList &cids, const QString &cam, const QString &act) {
                    World3d::World3dScene sc;
                    sc.sceneId = id;
                    sc.locationId = deck.id;
                    sc.hasPeople = people;
                    sc.clipType = people ? (spk.isEmpty() ? QStringLiteral("silent_emotion") : QStringLiteral("dialogue")) : QStringLiteral("env_product");
                    sc.speakerId = spk;
                    sc.listenerId = lst;
                    sc.characterIds = cids;
                    sc.cameraShot = cam;
                    sc.actionSummary = act;
                    sc.dialogueText = spk.isEmpty() ? QString{} : QStringLiteral("Test line.");
                    return sc;
                };

                const auto s1 = mk(QStringLiteral("sp_01"), true, QStringLiteral("mara"), QStringLiteral("officer"),
                                   {QStringLiteral("mara"), QStringLiteral("officer")}, QStringLiteral("medium_wide"),
                                   QStringLiteral("Mara faces Officer Vance calmly."));
                const auto s2 = mk(QStringLiteral("sp_02"), false, {}, {}, {}, QStringLiteral("tight detail"),
                                   QStringLiteral("The hovering robot servant pulls its silver tray of crystal flutes back."));
                const auto s3 = mk(QStringLiteral("sp_03"), true, QStringLiteral("officer"), QStringLiteral("sterling"),
                                   {QStringLiteral("officer"), QStringLiteral("sterling"), QStringLiteral("mara")}, QStringLiteral("medium_wide"),
                                   QStringLiteral("Officer Vance turns toward Mr. Sterling while Mara stands nearby."));
                const auto s4 = mk(QStringLiteral("sp_04"), true, QStringLiteral("officer"), QStringLiteral("sterling"),
                                   {QStringLiteral("officer"), QStringLiteral("sterling")}, QStringLiteral("medium_wide"),
                                   QStringLiteral("Officer Vance gestures toward the viewport as Mr. Sterling steps forward."));
                const auto s5 = mk(QStringLiteral("sp_05"), false, {}, {}, {}, QStringLiteral("wide_insert"),
                                   QStringLiteral("The First-Class viewport armchair overlooks deep space."));
                const auto s6 = mk(QStringLiteral("sp_06"), true, QStringLiteral("officer"), QStringLiteral("security"),
                                   {QStringLiteral("officer"), QStringLiteral("security")}, QStringLiteral("medium_wide"),
                                   QStringLiteral("Officer Vance summons help as the Deck Security Officer enters through the airlock."));
                const auto s7 = mk(QStringLiteral("sp_07"), true, {}, {},
                                   {QStringLiteral("mara")}, QStringLiteral("close_up"),
                                   QStringLiteral("Mara holds a calm resolute gaze."));
                const auto s8 = mk(QStringLiteral("sp_08"), true, {}, {},
                                   {QStringLiteral("mara"), QStringLiteral("officer"), QStringLiteral("security")}, QStringLiteral("wide_climax"),
                                   QStringLiteral("The Deck Security Officer steps forward to escort Mara out."));

                spState.scenes << s1 << s2 << s3 << s4 << s5 << s6 << s7 << s8;
                World3d::prepareStage(spState);

                const auto st1 = World3d::stageShot(spState, s1);
                requireW3d(st1["set"].toObject()["type"].toString() == QLatin1String("spaceship")
                           && !st1["set"].toObject()["warm"].toBool(true)
                           && st1["set"].toObject()["document"].toString() == QLatin1String("STARLINER MANIFEST"),
                           "Spaceship set overrides generic LLM 'hall' layout and keeps cool manifest staging");

                const auto st2 = World3d::stageShot(spState, s2);
                requireW3d(st2["shot"].toObject()["detail"].toString() == QLatin1String("robot_tray"),
                           "Spaceship robot/tray insert frames robot_tray instead of dark console");

                const auto st3 = World3d::stageShot(spState, s3);
                const auto st3Marks = st3["set"].toObject()["marks"].toObject();
                const double maraX = st3Marks["mara"].toArray()[0].toDouble();
                const double sterlingX = st3Marks["sterling"].toArray()[0].toDouble();
                requireW3d(qAbs(maraX - sterlingX) >= 0.65,
                           "Speaking to Sterling never teleports Sterling onto Mara's floor mark");

                const auto st4 = World3d::stageShot(spState, s4);
                QStringList st4Actors;
                for (const auto &av : st4["characters"].toArray()) st4Actors << av.toObject()["id"].toString();
                requireW3d(st4Actors.contains(QStringLiteral("mara")),
                           "Wide shot keeps previously present Mara on stage instead of vanishing her");
                requireW3d(st4["shot"].toObject()["walker"].toString() == QLatin1String("sterling"),
                           "When Sterling steps forward during Officer's line, Sterling walks (not Officer)");

                const auto st5 = World3d::stageShot(spState, s5);
                requireW3d(st5["shot"].toObject()["detail"].toString() == QLatin1String("chair"),
                           "Spaceship viewport armchair insert targets spaceship viewportChair");

                const auto st6 = World3d::stageShot(spState, s6);
                requireW3d(st6["shot"].toObject()["walker"].toString() == QLatin1String("security")
                           && st6["shot"].toObject()["from"].toArray()[2].toDouble() < -2.0,
                           "When Security enters during Officer's line, Security enters from the airlock (not Officer)");

                const auto st7 = World3d::stageShot(spState, s7);
                requireW3d(st7["shot"].toObject()["listener"].toString() == QLatin1String("officer"),
                           "Silent close-up preserves remembered eyeline toward Officer instead of snapping sideways");

                const auto st8 = World3d::stageShot(spState, s8);
                requireW3d(st8["shot"].toObject()["walker"].toString() == QLatin1String("security"),
                           "Silent climax action moves Security forward rather than moving Mara backward");
            }
        }

        // 15. Subtitle DNA -> World3D duration matching, text-only story first, then part-by-part 3D validation
        {
            QTemporaryDir dnaWs;
            requireW3d(dnaWs.isValid(), "temp workspace for Subtitle DNA -> World3D check");
            StoryTemplates::VideoStoryTemplateStore tplStore(dnaWs.path());

            StoryTemplates::VideoStoryTemplate tpl;
            tpl.id = QStringLiteral("sub-dna-90s");
            tpl.name = QStringLiteral("Comeback 90s Subtitles");
            tpl.inputMode = QStringLiteral("subtitles_only");
            tpl.durationSec = 90.0;
            tpl.socialNeedId = QStringLiteral("acceptance");
            tpl.narrativeMechanismId = QStringLiteral("secret_revelation");
            tpl.suggestedPartCount = 2;
            tpl.hookMechanic = QStringLiteral("Immediate exclusion threat in the first 15s with personal stakes.");
            tpl.escalationPattern = QStringLiteral("Two escalating snubs paired with two concrete clues.");
            tpl.cliffhangerPattern = QStringLiteral("Part 1 cuts on an active public entrance move.");
            StoryTemplates::StoryTemplateScene sc1;
            sc1.id = QStringLiteral("S01");
            sc1.partNumber = 1;
            sc1.sceneKind = QStringLiteral("Hook");
            sc1.emotionalGoal = QStringLiteral("Tension");
            sc1.emotionalGoalNote = QStringLiteral("Stakes established immediately.");
            StoryTemplates::StoryTemplateSubscene sub1;
            sub1.startSec = 0.0; sub1.endSec = 35.0;
            sub1.transcript = QStringLiteral("Source line never to copy verbatim.");
            sub1.speechKind = QStringLiteral("On-camera dialogue");
            sub1.viewKind = QStringLiteral("Medium Close-Up (MCU)");
            StoryTemplates::StoryTemplateSubscene sub2;
            sub2.startSec = 35.0; sub2.endSec = 45.0;
            sub2.transcript.clear();
            sub2.speechKind = QStringLiteral("Silent / Music only");
            sub2.sceneKind = QStringLiteral("Reaction");
            sub2.viewKind = QStringLiteral("Close-Up (CU)");
            sc1.subscenes << sub1 << sub2;
            StoryTemplates::StoryTemplateScene sc2;
            sc2.id = QStringLiteral("S02");
            sc2.partNumber = 2;
            sc2.sceneKind = QStringLiteral("Payoff / Resolution");
            sc2.emotionalGoal = QStringLiteral("Triumph / Pride");
            StoryTemplates::StoryTemplateSubscene sub3;
            sub3.startSec = 45.0; sub3.endSec = 90.0;
            sub3.transcript = QStringLiteral("Second half source line.");
            sub3.speechKind = QStringLiteral("On-camera dialogue");
            sub3.viewKind = QStringLiteral("Close-Up (CU)");
            sc2.subscenes << sub3;
            tpl.scenes << sc1 << sc2;
            tpl.reindexAndSyncBounds(true);
            requireW3d(tplStore.saveTemplate(tpl), "saved subtitle DNA template for World3D check");

            // Config validation allows 90s when template is attached, still rejects 90s without template
            World3d::World3dConfig cfgNoTpl;
            cfgNoTpl.idea = QStringLiteral("Original new story idea");
            cfgNoTpl.targetDurationSec = 90;
            cfgNoTpl.videoGeneratorIds = {QStringLiteral("g1")};
            requireW3d(!World3d::validateConfig(cfgNoTpl).isEmpty(),
                       "90s without Story DNA template must still be rejected");

            World3d::World3dConfig cfgWithTpl = cfgNoTpl;
            cfgWithTpl.sourceStoryTemplateId = tpl.id;
            cfgWithTpl.sourceTemplateDurationSec = 90;
            requireW3d(World3d::validateConfig(cfgWithTpl).isEmpty(),
                       "90s matching Subtitle DNA template passes World3D config validation");
            const auto roundCfg = World3d::World3dConfig::fromJson(cfgWithTpl.toJson());
            requireW3d(roundCfg.targetDurationSec == 90 && roundCfg.sourceStoryTemplateId == tpl.id,
                       "World3dConfig JSON round-trip preserves template-matched 90s duration");

            // WidgetWorld3dStudio applies Story DNA template -> matches 90s duration, 2 parts, need/mechanism, proportions & 3D review gate
            const QString projDir = QDir(dnaWs.path()).filePath(QStringLiteral("proj_dna"));
            QDir().mkpath(projDir);
            WidgetWorld3dStudio studio({}, nullptr, nullptr, dnaWs.path(), nullptr, &tplStore);
            studio.setProjectDir(projDir);
            auto *comboTpl = studio.findChild<QComboBox *>(QStringLiteral("comboWorld3dStoryTemplate"));
            auto *btnWriteText = studio.findChild<QPushButton *>(QStringLiteral("buttonWorld3dWriteStoryOnly"));
            auto *spinDur = studio.findChild<QDoubleSpinBox *>(QStringLiteral("spinWorld3dTargetMinutes"));
            requireW3d(comboTpl && comboTpl->count() >= 2, "World3D studio populates Story DNA template dropdown");
            requireW3d(btnWriteText != nullptr, "World3D studio exposes Write Story (Text) button for story-first step");

            requireW3d(studio.applyStoryTemplateById(tpl.id), "studio applied Story DNA template");
            const auto appliedState = studio.currentState();
            requireW3d(appliedState.config.targetDurationSec == 90
                       && appliedState.config.totalParts == 2
                       && appliedState.config.socialNeedId == QStringLiteral("acceptance")
                       && appliedState.config.narrativeMechanismId == QStringLiteral("secret_revelation")
                       && appliedState.config.humanValidate3dFirst
                       && !appliedState.config.storyTemplateDnaBrief.isEmpty()
                       && !appliedState.config.storyTemplateDnaBrief.contains(QStringLiteral("never to copy verbatim")),
                       "applying Story DNA matches subtitle length (90s), parts (2), need/mechanism, 3D validation gate, and anti-copying DNA brief");
            requireW3d(spinDur && std::abs(spinDur->value() - 1.5) < 0.02,
                       "target duration spinbox reflects exact 1.50 min (90s) subtitle length");

            // Verify Step 1 (text-only story) injects Story DNA + 90s target without video/3D rendering
            const QString capturedPromptPath = QDir(dnaWs.path()).filePath(QStringLiteral("dna_step1_prompt.txt"));
            class CaptureStep1Cli final : public AbstractCli
            {
            public:
                explicit CaptureStep1Cli(QString outPath) : m_outPath(std::move(outPath)) {}
                QString getName() const override { return QStringLiteral("CaptureStep1Cli"); }
                QString getDescription() const override { return QStringLiteral("Captures Step 1 prompt"); }
                bool canGenSvg() const override { return false; }
                bool canGenImages() const override { return false; }
                bool canGenVideosFromText() const override { return false; }
                bool canGenVideoFromImages() const override { return false; }
                QString getExecutable() const override { return QStringLiteral("python3"); }
                bool promptViaStdin() const override { return true; }
                QStringList promptArgs() const override
                {
                    return {
                        QStringLiteral("-c"),
                        QStringLiteral(
                            "import json, sys\n"
                            "p = sys.stdin.read()\n"
                            "open(sys.argv[1], 'a', encoding='utf-8').write(p + '\\n---\\n')\n"
                            "print(json.dumps({'title':'Original 90s Adaptation','hook':'Walk out now or lose the studio.',"
                            "'description':'Part 1','script':'=== PART 1 ===\\nNORA: \"Wait.\"\\n=== PART 2 ===\\nNORA: \"Done.\"'}))"),
                        m_outPath
                    };
                }
            private:
                QString m_outPath;
            };
            QFile::remove(capturedPromptPath);
            CaptureStep1Cli capCli(capturedPromptPath);
            World3d::World3dProductionWorkflow dnaWf;
            dnaWf.setProjectDir(projDir);
            auto st = appliedState;
            st.config.idea = QStringLiteral("A quiet architect discovers her partner erased her signature before the unveiling.");
            st.config.videoGeneratorIds = {QStringLiteral("g1")};
            dnaWf.setState(st);
            World3d::World3dProductionWorkflow::RunContext dnaCtx;
            dnaCtx.scriptCli = &capCli;
            const auto r1 = awaitW3d(dnaWf.runStep1InitialScript(dnaCtx));
            requireW3d(r1.ok && dnaWf.state().scenes.isEmpty() && !dnaWf.state().initialScript.isEmpty(),
                       "Step 1 wrote text-only new story first with zero scenes/3D/video generated");
            QFile pf(capturedPromptPath);
            requireW3d(pf.open(QIODevice::ReadOnly), "captured Step 1 prompt file");
            const QString step1Prompt = QString::fromUtf8(pf.readAll());
            requireW3d(step1Prompt.contains(QStringLiteral("90-second"))
                       && step1Prompt.contains(QStringLiteral("STORY DNA TEMPLATE"))
                       && step1Prompt.contains(QStringLiteral("2 part(s)")),
                       "Step 1 prompt targets exact 90s subtitle length, 2 parts, and injects abstract Story DNA");

            // 15b. Flash-Forward Cold-Open Begins + Multiple Versions per Intense Scene
            // (plays intense later scene FIRST as preview, then plays TRUE beginning from scene 0 and REPLAYS intense scene later!)
            tpl.hasColdOpenPreview = true;
            tpl.trueBeginSec = 18.0;
            tpl.coldOpenReplayStartSec = 60.0;
            tpl.coldOpenReplayEndSec = 78.0;
            tpl.coldOpenPreviewPattern = QStringLiteral("Preview the false-hope confrontation without spoiling the secret.");
            requireW3d(tplStore.saveTemplate(tpl), "re-saved template with hasColdOpenPreview=true");
            requireW3d(studio.applyStoryTemplateById(tpl.id), "re-applied cold-open Story DNA template");
            const auto ffApplied = studio.currentState();
            requireW3d(ffApplied.config.enableFlashForwardBegins
                       && ffApplied.config.numberOfBegins >= 3
                       && ffApplied.config.intenseSceneVersions >= 2,
                       "applying cold-open Story DNA auto-enables flash-forward begins & >=2 intense scene versions");

            const QString ffProjDir = QDir(dnaWs.path()).filePath(QStringLiteral("proj_ff_begins"));
            QDir().mkpath(ffProjDir);
            World3d::World3dProductionWorkflow ffWf;
            ffWf.setProjectDir(ffProjDir);
            auto &ffs = ffWf.mutableState();
            ffs.config.idea = QStringLiteral("Flash-forward multi-version intense begins check");
            ffs.config.threeDOnly = true;
            ffs.config.numberOfBegins = 5;        // Begin 1 (true start) + 2 intense scenes × 2 versions = 5 begins
            ffs.config.minSecBegin = 5;
            ffs.config.enableFlashForwardBegins = true;
            ffs.config.intenseSceneVersions = 2;
            ffs.openingHooksOptimized = true;
            World3d::World3dCharacter chHero;
            chHero.id = QStringLiteral("hero");
            chHero.name = QStringLiteral("Hero");
            chHero.role = QStringLiteral("heroine");
            ffs.characters << chHero;
            World3d::World3dLocation locMain;
            locMain.id = QStringLiteral("cabin");
            locMain.name = QStringLiteral("Main Cabin");
            ffs.locations << locMain;

            auto makeFfScene = [&](const QString &id, int order, double dur, const QString &mood, const QString &line) {
                World3d::World3dScene sc;
                sc.sceneId = id;
                sc.partNumber = 1;
                sc.orderIndex = order;
                sc.clipType = QStringLiteral("dialogue");
                sc.targetDurationSec = dur;
                sc.locationId = QStringLiteral("cabin");
                sc.characterIds = {QStringLiteral("hero")};
                sc.speakerId = QStringLiteral("hero");
                sc.hasPeople = true;
                sc.mood = mood;
                sc.emotionalBeat = mood;
                sc.dialogueText = line;
                sc.actionSummary = line;
                sc.visualDescription = line;
                sc.state = QStringLiteral("APPROVED");
                return sc;
            };
            ffs.scenes
                << makeFfScene(QStringLiteral("s01"), 0, 3.0, QStringLiteral("calm"), QStringLiteral("True beginning: I boarded straight from the tarmac."))
                << makeFfScene(QStringLiteral("s02"), 1, 3.2, QStringLiteral("setup"), QStringLiteral("I am flying north for my daughter's ceremony."))
                << makeFfScene(QStringLiteral("s03"), 2, 3.0, QStringLiteral("tension"), QStringLiteral("Sir, this is first class — check your boarding pass!"))
                << makeFfScene(QStringLiteral("s04"), 3, 3.5, QStringLiteral("humiliation shock"), QStringLiteral("Security! Escort this grease-covered mechanic out now!"))
                << makeFfScene(QStringLiteral("s05"), 4, 3.2, QStringLiteral("shock confrontation"), QStringLiteral("Mr. Richard, you actually know this broke mechanic?!"))
                << makeFfScene(QStringLiteral("s06"), 5, 3.5, QStringLiteral("betrayal twist"), QStringLiteral("Haha, your acting is insane — you could be in Hollywood!"))
                << makeFfScene(QStringLiteral("s07"), 6, 3.2, QStringLiteral("reveal threat"), QStringLiteral("You own this airline? Prove who authorized that rule!"))
                << makeFfScene(QStringLiteral("s08"), 7, 3.5, QStringLiteral("reveal ultimatum"), QStringLiteral("Chairman, I am so sorry — I will handle this right now!"));

            World3d::World3dProductionWorkflow::RunContext ffCtx;
            const auto ffGenRes = awaitW3d(ffWf.generateBeginVariants(ffCtx));
            requireW3d(ffGenRes.ok && ffWf.state().beginVariants.size() == 5,
                       "generateBeginVariants created 5 begins (Begin 1 true start + 2 intense scenes × 2 versions)");
            requireW3d(!ffWf.state().beginVariants[0].isFlashForwardPreview(),
                       "Begin 1 stays true chronological beginning (replace_prefix)");
            int ffCount = 0;
            int v1Count = 0;
            int v2Count = 0;
            for (int bi = 1; bi < ffWf.state().beginVariants.size(); ++bi)
            {
                const auto &bv = ffWf.state().beginVariants[bi];
                if (bv.isFlashForwardPreview())
                {
                    ++ffCount;
                    requireW3d(!bv.sourceSceneIds.isEmpty(), "flash-forward variant records source intense scene IDs");
                    if (bv.intenseVersionIndex == 1) ++v1Count;
                    if (bv.intenseVersionIndex == 2) ++v2Count;
                }
            }
            requireW3d(ffCount == 4 && v1Count == 2 && v2Count == 2,
                       "generated 4 flash-forward begins covering 2 intense scenes × 2 versions each");

            // Attach dummy clip files and verify deliveryClips for a flash-forward Begin:
            // prepends preview clips FIRST, then plays ALL 8 chronological scenes from s01 (true beginning)
            // so the previewed intense scene naturally REPLAYS later in full context!
            const QString dummyClipDir = QDir(ffProjDir).filePath(QStringLiteral("dummy_clips"));
            QDir().mkpath(dummyClipDir);
            auto touchClip = [&](World3d::World3dScene &sc) {
                const QString p = QDir(dummyClipDir).filePath(sc.sceneId + QStringLiteral(".mp4"));
                QFile f(p);
                requireW3d(f.open(QIODevice::WriteOnly), "write dummy clip");
                f.write("mp4");
                sc.voiced3dClipPath = p;
                sc.finalClipPath = p;
            };
            for (auto &sc : ffWf.mutableState().scenes) touchClip(sc);
            for (auto &bv : ffWf.mutableState().beginVariants)
            {
                for (auto &sc : bv.scenes) touchClip(sc);
            }

            const QStringList b1Clips = ffWf.finishedOpeningClips(0);
            const QStringList b2Clips = ffWf.finishedOpeningClips(1);
            const int b2PreviewSize = ffWf.state().beginVariants[1].scenes.size();
            requireW3d(b1Clips.size() == 8 && b1Clips.first().endsWith(QStringLiteral("s01.mp4")),
                       "Begin 1 plays chronological scenes s01..s08 (8 clips)");
            requireW3d(b2Clips.size() == b2PreviewSize + 8
                       && b2Clips.first().endsWith(QStringLiteral("begin2_s01.mp4"))
                       && b2Clips[b2PreviewSize].endsWith(QStringLiteral("s01.mp4")),
                       "Flash-forward Begin 2 plays preview FIRST, then true beginning s01..s08 (replaying intense scene later!)");

            // JSON round-trip preserves flash-forward begin metadata
            const auto rtFfState = World3d::World3dProductionState::fromJson(ffWf.state().toJson());
            requireW3d(rtFfState.config.enableFlashForwardBegins
                       && rtFfState.config.intenseSceneVersions == 2
                       && rtFfState.beginVariants.size() == 5
                       && rtFfState.beginVariants[1].isFlashForwardPreview()
                       && !rtFfState.beginVariants[1].sourceSceneIds.isEmpty(),
                       "World3dProductionState JSON round-trip preserves flash-forward begin variants");
        }

        // 16. Verify Google Flow native acted audio + locked voice profiles + shared Flow project workspace + smart silence trim
        {
            World3d::World3dConfig flowCfg;
            requireW3d(flowCfg.useNativeFlowAudio == true, "World3dConfig::useNativeFlowAudio defaults to true");
            flowCfg.useNativeFlowAudio = false;
            requireW3d(!World3d::World3dConfig::fromJson(flowCfg.toJson()).useNativeFlowAudio,
                       "World3dConfig::useNativeFlowAudio persists false in JSON");
            requireW3d(World3d::World3dConfig::fromJson(QJsonObject{}).useNativeFlowAudio,
                       "Legacy manifest without useNativeFlowAudio defaults to true");

            WidgetWorld3dStudio flowStudio({}, nullptr, nullptr, workDir.absolutePath(), nullptr);
            auto *chkFlowAudio = flowStudio.findChild<QCheckBox *>(QStringLiteral("checkWorld3dNativeFlowAudio"));
            auto *chk3d = flowStudio.findChild<QCheckBox *>(QStringLiteral("checkWorld3dOnly"));
            requireW3d(chkFlowAudio && chkFlowAudio->isChecked() && chkFlowAudio->isEnabled(),
                       "WidgetWorld3dStudio exposes checkWorld3dNativeFlowAudio checked and enabled by default");
            chk3d->setChecked(true);
            requireW3d(!chkFlowAudio->isEnabled(),
                       "checkWorld3dNativeFlowAudio disables when 3D generation only is enabled");

            World3d::World3dCharacter chOfficer;
            chOfficer.id = QStringLiteral("officer");
            chOfficer.name = QStringLiteral("Officer Vance");
            chOfficer.gender = QStringLiteral("male");
            chOfficer.role = QStringLiteral("antagonist");
            chOfficer.voiceId = QStringLiteral("bm_george");
            chOfficer.voiceLang = QStringLiteral("en-gb");
            const QString prof1 = World3d::buildLockedVoiceProfile(chOfficer);
            const QString prof2 = World3d::buildLockedVoiceProfile(chOfficer);
            requireW3d(prof1 == prof2
                       && prof1.contains(QStringLiteral("LOCKED VOICE PROFILE for Officer Vance"))
                       && prof1.contains(QStringLiteral("British male baritone"))
                       && prof1.contains(QStringLiteral("NO background music")),
                       "buildLockedVoiceProfile returns deterministic vocal lock prompt per character");

            class MockFlowNativeGen final : public AbstractVideoGenerator
            {
            public:
                mutable int callCount = 0;
                mutable QStringList seenPrompts;
                mutable QStringList seenConvUrls;
                mutable QStringList seenChatModes;
                QString getId() const override { return QStringLiteral("google-flow-browser"); }
                QString getName() const override { return QStringLiteral("Mock Google Flow Native"); }
                Capabilities capabilities() const override
                {
                    Capabilities c;
                    c.supportsSubjectReferenceImages = true;
                    c.supportsStartEndFrames = true;
                    c.supportsStrictFirstFrameLock = true;
                    c.minDurationSec = 3;
                    c.maxDurationSec = 15;
                    return c;
                }
                QCoro::Task<Result> generate(const QString &prompt, const QStringList &,
                                             const QString &outputDir, const QVariantMap &settings) const override
                {
                    co_await QCoro::sleepFor(std::chrono::milliseconds(5));
                    ++callCount;
                    seenPrompts << prompt;
                    seenConvUrls << settings.value(QStringLiteral("conversationUrl")).toString();
                    seenChatModes << settings.value(QStringLiteral("chatMode")).toString();
                    QDir{}.mkpath(outputDir);
                    const QString p = QDir(outputDir).absoluteFilePath(QStringLiteral("flow_native_%1.mp4").arg(callCount));
                    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
                    // 7.0s clip with active speech tone from 0.8s..3.2s followed by 3.8s dead silence
                    QProcess proc;
                    proc.start(ffmpeg, {
                        QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"),
                        QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("color=c=navy:s=180x320:d=7.0:r=15"),
                        QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("sine=frequency=440:duration=2.4:sample_rate=48000"),
                        QStringLiteral("-filter_complex"), QStringLiteral("[1:a]adelay=800:all=1,apad=whole_dur=7.0[a]"),
                        QStringLiteral("-map"), QStringLiteral("0:v:0"), QStringLiteral("-map"), QStringLiteral("[a]"),
                        QStringLiteral("-c:v"), QStringLiteral("libx264"), QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
                        QStringLiteral("-c:a"), QStringLiteral("aac"), p
                    });
                    requireW3d(proc.waitForFinished(15000) && proc.exitCode() == 0 && QFileInfo::exists(p),
                               "encode audible mock Google Flow clip");
                    Result r;
                    r.videoPath = p;
                    r.conversationUrl = QStringLiteral("https://flow.google.com/tools/flow/project/proj123/edit/clip_%1").arg(callCount);
                    r.promptSubmitted = true;
                    co_return r;
                }
            };

            MockFlowNativeGen mockFlowNative;
            AbstractVideoGenerator::Recorder recFlowNative(&mockFlowNative);

            const QDir fnDir(workDir.absoluteFilePath(QStringLiteral("project_flow_native_audio")));
            fnDir.mkpath(QStringLiteral("."));
            World3d::World3dProductionWorkflow wfFn;
            wfFn.setProjectDir(fnDir.absolutePath());
            auto &fns = wfFn.mutableState();
            fns.config.idea = QStringLiteral("Google Flow native audio uniformity check");
            fns.config.styleId = QStringLiteral("realistic");
            fns.config.threeDOnly = false;
            fns.config.humanValidate3dFirst = false;
            fns.config.useNativeFlowAudio = true;
            fns.config.videoGeneratorIds = {genGemini.getId(), mockFlowNative.getId()};
            fns.config.preferredFaceVideoGeneratorId.clear();
            fns.config.policyFallbackCliName.clear();
            fns.characters << chOfficer;
            fns.locations << fl;
            World3d::World3dScene fn1 = makeScene(QStringLiteral("fn_s1"), QStringLiteral("dialogue"), QStringLiteral("Clear this table now."));
            fn1.characterIds = {chOfficer.id}; fn1.speakerId = chOfficer.id;
            World3d::World3dScene fn2 = makeScene(QStringLiteral("fn_s2"), QStringLiteral("dialogue"), QStringLiteral("Our dress code bans overalls."));
            fn2.characterIds = {chOfficer.id}; fn2.speakerId = chOfficer.id;
            fns.scenes << fn1 << fn2;

            requireW3d(awaitW3d(wfFn.runStep6Render3dWorld(ctx)).ok, "Step 6 ok for Flow native audio test");
            requireW3d(awaitW3d(wfFn.runStep7To9StyledVideoAndQa(ctx)).ok, "Step 7-9 ok for Flow native audio test");
            requireW3d(mockFlowNative.callCount == 2,
                       "Step 7 preferred google-flow-browser for BOTH dialogue cuts when useNativeFlowAudio is enabled");
            requireW3d(mockFlowNative.seenPrompts[0].contains(QStringLiteral("LOCKED VOICE PROFILE for Officer Vance"))
                       && mockFlowNative.seenPrompts[1].contains(QStringLiteral("LOCKED VOICE PROFILE for Officer Vance")),
                       "Both Flow cuts received identical LOCKED VOICE PROFILE prompt block");
            requireW3d(wfFn.state().flowProjectUrl == QStringLiteral("https://flow.google.com/tools/flow/project/proj123")
                       && mockFlowNative.seenConvUrls[1] == QStringLiteral("https://flow.google.com/tools/flow/project/proj123")
                       && mockFlowNative.seenChatModes[1] == QStringLiteral("conversation"),
                       "Second Flow cut reused shared Flow project workspace URL cleanly (stripped /edit/...)");
            const auto fnMeta1 = awaitW3d(VideoClipProcessing::probeMetadata(wfFn.state().scenes[0].finalClipPath));
            requireW3d(fnMeta1.hasAudio && fnMeta1.durationSec >= 2.8 && fnMeta1.durationSec <= 4.5,
                       "Native Flow clip kept audio intact and auto-trimmed 3.8s of dead trailing silence cleanly");
        }

        // 17. Verify Setup tab remains accessible in read-only mode while awaiting 3D approval (copy-pasteable!)
        {
            const QDir roDir(workDir.absoluteFilePath(QStringLiteral("project_3d_review_readonly_setup")));
            roDir.mkpath(QStringLiteral("."));
            const QString previewMp4 = roDir.absoluteFilePath(QStringLiteral("part1_preview.mp4"));
            requireW3d(makeSolidTestMp4(previewMp4, 1.5, QStringLiteral("navy")), "create dummy 3D preview mp4");

            World3d::World3dProductionState roState;
            roState.config.idea = QStringLiteral("Copyable futuristic starliner idea");
            roState.config.openingIdea = QStringLiteral("Copyable opening direction");
            roState.config.styleId = QStringLiteral("realistic");
            roState.config.threeDOnly = false;
            roState.config.humanValidate3dFirst = true;
            roState.config.totalParts = 1;
            roState.stage = QStringLiteral("AWAITING_3D_APPROVAL");
            roState.partPreview3dPaths.insert(1, previewMp4);
            roState.previewRevisions.insert(1, QStringLiteral("rev_pending_1"));
            World3d::World3dScene sc;
            sc.sceneId = QStringLiteral("s1");
            sc.partNumber = 1;
            sc.state = QStringLiteral("3D_READY");
            roState.scenes << sc;
            requireW3d(roState.saveToFile(roDir.absoluteFilePath(QStringLiteral("world_3d_production.json"))),
                       "save awaiting-3d-approval manifest");

            WidgetWorld3dStudio roStudio({}, nullptr, nullptr, workDir.absolutePath(), nullptr);
            roStudio.setProjectDir(roDir.absolutePath());
            auto *tabs = roStudio.findChild<QTabWidget *>(QStringLiteral("tabWidgetWorld3dStudio"));
            auto *ideaEdit = roStudio.findChild<QPlainTextEdit *>(QStringLiteral("plainTextWorld3dIdea"));
            auto *dirEdit = roStudio.findChild<QPlainTextEdit *>(QStringLiteral("plainTextWorld3dOpeningIdea"));
            auto *banner = roStudio.findChild<QLabel *>(QStringLiteral("labelWorld3dSetupReadOnlyBanner"));
            auto *comboStyle = roStudio.findChild<QComboBox *>(QStringLiteral("comboWorld3dStyle"));
            requireW3d(tabs && ideaEdit && dirEdit && banner && comboStyle,
                       "Setup tab widgets exist");
            requireW3d(tabs->currentIndex() == 3,
                       "Opening a project awaiting 3D approval lands on Tab 4 (Filmstrip review)");
            requireW3d(tabs->isTabEnabled(0) && !tabs->isTabEnabled(1) && !tabs->isTabEnabled(2),
                       "Tab 0 (Setup) remains enabled while awaiting 3D approval (Tabs 1-2 stay disabled)");
            requireW3d(ideaEdit->isEnabled() && ideaEdit->isReadOnly()
                       && ideaEdit->toPlainText() == roState.config.idea
                       && dirEdit->isEnabled() && dirEdit->isReadOnly()
                       && dirEdit->toPlainText() == roState.config.openingIdea,
                       "Idea and Story direction remain enabled & read-only for copy-paste");
            requireW3d(!banner->isHidden() && !comboStyle->isEnabled(),
                       "Read-only banner is shown and mutating setup controls are disabled during 3D review");
            tabs->setCurrentIndex(0);
            requireW3d(tabs->currentIndex() == 0,
                       "User can switch to Tab 0 to view and copy setup while awaiting 3D approval");
        }

        // 18. Verify interactive per-card "Redesign with feedback…" during reference review
        {
            const QString redesignCliScript = workDir.absoluteFilePath(QStringLiteral("mock_redesign_cli.py"));
            {
                QFile f(redesignCliScript);
                requireW3d(f.open(QIODevice::WriteOnly), "write mock_redesign_cli.py");
                const QByteArray py =
                    "import json, sys\n"
                    "prompt = sys.stdin.read()\n"
                    "if 'Design small solid 3D models' in prompt:\n"
                    "    idx = prompt.rfind('[{')\n"
                    "    briefs = json.loads(prompt[idx:])\n"
                    "    models = []\n"
                    "    for b in briefs:\n"
                    "        fb = b.get('feedback', '')\n"
                    "        col = '#d4af37' if 'diamond' in fb.lower() else '#791634'\n"
                    "        models.append({'id': b['id'], 'shapes': [['box', 0, 25, 0, 50, 30, 20, col]]})\n"
                    "    print(json.dumps({'models': models}))\n"
                    "else:\n"
                    "    print(json.dumps({'ok': True}))\n";
                requireW3d(f.write(py) == py.size(), "write mock_redesign_cli bytes");
            }
            NamedStubCli redesignCli(QStringLiteral("Mock Redesign 3D CLI"), redesignCliScript, false);

            World3d::World3dProductionWorkflow rdWf;
            rdWf.setProjectDir(workDir.absoluteFilePath(QStringLiteral("reference-redesign-check")));
            auto &rs = rdWf.mutableState();
            rs.config.totalParts = 1;
            rs.config.threeDOnly = true;
            rs.config.reviewStage = true;
            World3d::World3dLocation shop;
            shop.id = QStringLiteral("boutique_rd");
            shop.name = QStringLiteral("Luxury heels boutique");
            rs.locations << shop;
            World3d::World3dCharacter ch;
            ch.id = QStringLiteral("lily"); ch.name = QStringLiteral("Lily"); ch.gender = QStringLiteral("female");
            rs.characters << ch;
            World3d::World3dScene s1;
            s1.sceneId = QStringLiteral("rd_room"); s1.locationId = shop.id; s1.hasPeople = true;
            s1.characterIds = {ch.id}; s1.clipType = QStringLiteral("silent_emotion");
            s1.actionSummary = QStringLiteral("Lily stands inside the boutique.");
            World3d::World3dScene s2;
            s2.sceneId = QStringLiteral("rd_heels"); s2.locationId = shop.id; s2.hasPeople = false;
            s2.clipType = QStringLiteral("env_product");
            s2.actionSummary = QStringLiteral("Burgundy heels on the velvet display plinth.");
            rs.scenes << s1 << s2;

            World3d::World3dProductionWorkflow::RunContext rdCtx;
            rdCtx.threeDGenCli = &redesignCli;
            int interactiveVisits = 0;
            bool sawUpdatedBanner = false;
            rdCtx.reviewStageInteractive = [&](const QList<QPair<QString, QString>> &cards, const QString &report) {
                ++interactiveVisits;
                requireW3d(cards.size() == 2, "Interactive review receives both sample cards");
                World3d::World3dProductionWorkflow::RunContext::StageReviewAction act;
                if (interactiveVisits == 1)
                {
                    act.redesignIndex = 1; // Redesign card #2 (the burgundy heels insert)
                    act.feedback = QStringLiteral("Add diamond swallow clips on the vamps");
                }
                else
                {
                    sawUpdatedBanner = report.contains(QStringLiteral("Updated sample 2"));
                    act.approve = true;
                }
                return act;
            };

            const auto rdRes = awaitW3d(rdWf.runStep6Render3dWorld(rdCtx));
            requireW3d(rdRes.ok && interactiveVisits == 2 && sawUpdatedBanner,
                       "Redesign with feedback regenerates the chosen sample card and reopens review cleanly");
            const auto stagedHeels = World3d::stageShot(rdWf.state(), rdWf.state().scenes[1]);
            requireW3d(stagedHeels["shot"].toObject()["detail"].toString() == QLatin1String("custom")
                       && stagedHeels["shot"].toObject()["redesigned"].toBool(false),
                       "Human feedback redesign overrides built-in prop insert with custom redesigned 3D model");
        }

        // 19. Silent reaction + silent action strict 1-3s bounds & 180-minute max target duration
        {
            double mn = 0.0, mx = 0.0;
            World3d::clipTypeDurationBounds(QStringLiteral("silent_emotion"), &mn, &mx);
            requireW3d(qFuzzyCompare(mn, 1.0) && qFuzzyCompare(mx, 3.0),
                       "silent_emotion duration bounds must be strictly 1-3s");
            World3d::clipTypeDurationBounds(QStringLiteral("other_action"), &mn, &mx);
            requireW3d(qFuzzyCompare(mn, 1.0) && qFuzzyCompare(mx, 3.0),
                       "other_action duration bounds must be strictly 1-3s");

            auto clampedEmo = World3d::World3dScene::fromJson(QJsonObject{
                {QStringLiteral("sceneId"), QStringLiteral("emo_long")},
                {QStringLiteral("clipType"), QStringLiteral("silent_emotion")},
                {QStringLiteral("targetDurationSec"), 5.5},
            });
            requireW3d(qFuzzyCompare(clampedEmo.targetDurationSec, 5.5),
                       "World3dScene::fromJson preserves persisted legacy durations on reload");
            World3d::clampSilentSceneDuration(clampedEmo);
            requireW3d(qFuzzyCompare(clampedEmo.targetDurationSec, 3.0),
                       "clampSilentSceneDuration clamps >3s silent_emotion down to 3.0s");

            auto clampedAct = World3d::World3dScene::fromJson(QJsonObject{
                {QStringLiteral("sceneId"), QStringLiteral("act_long")},
                {QStringLiteral("clipType"), QStringLiteral("other_action")},
                {QStringLiteral("targetDurationSec"), 4.8},
            });
            World3d::clampSilentSceneDuration(clampedAct);
            requireW3d(qFuzzyCompare(clampedAct.targetDurationSec, 3.0),
                       "clampSilentSceneDuration clamps >3s other_action down to 3.0s");

            World3d::World3dProductionState overState;
            overState.config.targetDurationSec = 10;
            overState.config.sourceStoryTemplateId = QStringLiteral("tpl_test");
            overState.config.sourceTemplateDurationSec = 10;
            World3d::World3dScene badSilent;
            badSilent.sceneId = QStringLiteral("bad_silent");
            badSilent.clipType = QStringLiteral("silent_emotion");
            badSilent.targetDurationSec = 3.5;
            badSilent.actionSummary = QStringLiteral("Claire exhales slowly.");
            overState.scenes << badSilent;
            const QStringList planIssues = World3d::validateScenePlan(overState, 100.0);
            bool flaggedOver3s = false;
            for (const QString &iss : planIssues)
            {
                if (iss.contains(QStringLiteral("bad_silent")) && iss.contains(QStringLiteral("1-3s")))
                {
                    flaggedOver3s = true;
                }
            }
            requireW3d(flaggedOver3s, "validateScenePlan rejects >3s silent_emotion scene");

            QTemporaryDir durDir;
            requireW3d(durDir.isValid(), "temp dir for 180-min duration UI check");
            World3d::World3dProductionState longSt;
            longSt.config.sourceStoryTemplateId = QStringLiteral("tpl_42m");
            longSt.config.sourceStoryTemplateName = QStringLiteral("42-min Drama");
            longSt.config.sourceTemplateDurationSec = 2564;
            longSt.config.targetDurationSec = 2564;
            longSt.saveToFile(QDir(durDir.path()).filePath(QStringLiteral("world_3d_production.json")));

            WidgetWorld3dStudio durStudio({}, nullptr, nullptr, durDir.path());
            durStudio.setProjectDir(durDir.path());
            auto *spinMins = durStudio.findChild<QDoubleSpinBox *>(QStringLiteral("spinWorld3dTargetMinutes"));
            requireW3d(spinMins != nullptr, "spinWorld3dTargetMinutes widget present");
            requireW3d(qFuzzyCompare(spinMins->maximum(), 180.0),
                       "Target duration spinbox maximum raised to 180 minutes");
            requireW3d(std::abs(spinMins->value() - (2564.0 / 60.0)) < 0.05,
                       "42.73-min (2564s) Story DNA duration is preserved without clamping to 30 min");
            spinMins->setValue(180.0);
            requireW3d(qFuzzyCompare(spinMins->value(), 180.0),
                       "Target duration spinbox accepts full 180.0 minutes");
            auto *spinParts = durStudio.findChild<QSpinBox *>(QStringLiteral("spinWorld3dTotalParts"));
            requireW3d(spinParts != nullptr && spinParts->maximum() == 60,
                       "Total parts spinbox maximum raised to 60 parts");
            spinParts->setValue(21);
            requireW3d(spinParts->value() == 21,
                       "Total parts spinbox accepts 21 parts");
            spinParts->setValue(60);
            requireW3d(spinParts->value() == 60,
                       "Total parts spinbox accepts up to 60 parts");
            World3d::World3dConfig cfg21;
            cfg21.totalParts = 21;
            requireW3d(World3d::World3dConfig::fromJson(cfg21.toJson()).totalParts == 21,
                       "World3dConfig JSON round-trip preserves 21 parts (up to 60)");
        }

        // 20. Rejecting openings never re-triggers character/set approval & fast Full-Part-1 opening switching
        {
            QTemporaryDir fastDir;
            requireW3d(fastDir.isValid(), "temp dir for opening-rejection & fast switch check");
            World3d::World3dProductionWorkflow fastWf;
            fastWf.setProjectDir(fastDir.path());
            auto &fs = fastWf.mutableState();
            fs.config.idea = QStringLiteral("Opening rejection keeps reference approval");
            fs.config.styleId = QStringLiteral("realistic");
            fs.config.threeDOnly = false;
            fs.config.humanValidate3dFirst = true;
            fs.config.reviewStage = true;
            fs.config.totalParts = 1;
            fs.config.numberOfBegins = 2;
            fs.openingPrefixSceneCount = 1;

            World3d::World3dLocation loc;
            loc.id = QStringLiteral("hall"); loc.name = QStringLiteral("Grand Hall");
            fs.locations << loc;
            World3d::World3dCharacter ch;
            ch.id = QStringLiteral("elena"); ch.name = QStringLiteral("Elena");
            ch.gender = QStringLiteral("female"); ch.baseOutfit = QStringLiteral("Navy dress");
            fs.characters << ch;

            World3d::World3dScene s1;
            s1.sceneId = QStringLiteral("s1"); s1.partNumber = 1; s1.locationId = loc.id;
            s1.characterIds = {ch.id}; s1.hasPeople = true; s1.clipType = QStringLiteral("silent_emotion");
            s1.targetDurationSec = 2.0; s1.actionSummary = QStringLiteral("Elena enters the hall.");
            World3d::World3dScene s2 = s1;
            s2.sceneId = QStringLiteral("s2"); s2.actionSummary = QStringLiteral("Elena pauses at the table.");
            fs.scenes << s1 << s2;

            World3d::World3dBeginVariant b1;
            b1.variantIndex = 1; b1.label = QStringLiteral("Begin 1"); b1.scenes << s1;
            World3d::World3dBeginVariant b2;
            b2.variantIndex = 2; b2.label = QStringLiteral("Begin 2");
            World3d::World3dScene b2s1 = s1;
            b2s1.sceneId = QStringLiteral("b2_s1"); b2s1.actionSummary = QStringLiteral("Elena looks back sharply.");
            b2.scenes << b2s1;
            fs.beginVariants << b1 << b2;

            int reviewVisits = 0;
            World3d::World3dProductionWorkflow::RunContext fctx;
            fctx.reviewStage = [&](const QList<QPair<QString, QString>> &, const QString &) {
                ++reviewVisits;
                return true;
            };
            const auto firstRun = awaitW3d(fastWf.runStep6Render3dWorld(fctx, -1, 1));
            requireW3d(firstRun.ok && reviewVisits == 1,
                       "First Step 6 run shows character/set reference review exactly once");

            // Reject Begin 1 -> Begin 2 becomes active; re-running Step 6 must NOT re-open reference approval!
            requireW3d(fastWf.setOpeningDecision(0, World3d::OpeningDecision::Rejected).ok,
                       "Reject Begin 1 succeeds");
            const auto secondRun = awaitW3d(fastWf.runStep6Render3dWorld(fctx, -1, 1));
            requireW3d(secondRun.ok && reviewVisits == 1,
                       "Rejecting Begin 1 keeps per-item reference approval without re-asking character approval");

            // Fast Full Part 1 opening preview assembles cleanly for Begin 2 and updates active preview revision
            const auto fastB2 = awaitW3d(fastWf.assemblePart1PreviewForOpening(1));
            requireW3d(fastB2.ok && QFileInfo::exists(fastB2.outputPath)
                       && fastB2.outputPath.contains(QStringLiteral("_b2"))
                       && !fastWf.state().previewRevisions.value(1).isEmpty(),
                       "assemblePart1PreviewForOpening builds Full Part 1 cut for Begin 2 and keeps approval ready");
        }

        // 21. Story DNA priority: default openingIdea detection, rescaled DNA brief, & balanced subtitle-only proportions
        {
            World3d::World3dConfig defCfg;
            requireW3d(!defCfg.hasCustomOpeningIdea(), "Default World3dConfig openingIdea is not treated as custom");
            defCfg.openingIdea = QStringLiteral("Custom noir opening in rain.");
            requireW3d(defCfg.hasCustomOpeningIdea(), "Modified openingIdea is detected as custom");

            StoryTemplates::VideoStoryTemplate contTpl;
            contTpl.id = QStringLiteral("tpl_cont");
            contTpl.name = QStringLiteral("Continuous 42m Transcript");
            contTpl.inputMode = QStringLiteral("subtitles_only");
            contTpl.durationSec = 2564.0;
            StoryTemplates::StoryTemplateScene s1;
            s1.id = QStringLiteral("S01");
            s1.startSec = 0.0; s1.endSec = 2564.0;
            StoryTemplates::StoryTemplateSubscene sub1;
            sub1.startSec = 0.0; sub1.endSec = 2564.0;
            sub1.transcript = QStringLiteral("Continuous narration line.");
            s1.subscenes << sub1;
            contTpl.scenes << s1;

            const auto props = contTpl.computeWorld3dProportions();
            requireW3d(props.dialoguePct == 75 && props.silentEmotionPct == 10
                       && props.environmentDetailPct == 10 && props.otherActionPct == 5,
                       "Continuous subtitle-only DNA falls back to 75/10/10/5 instead of 100/0/0/0");

            const QString scaledBrief = contTpl.buildWorld3dStoryDnaBrief(/*overridePartCount=*/3, /*overrideTargetSec=*/480);
            requireW3d(scaledBrief.contains(QStringLiteral("~480 seconds"))
                       && scaledBrief.contains(QStringLiteral("3 part(s)"))
                       && scaledBrief.contains(QStringLiteral("ZERO SOURCE-PROP LEAKAGE")),
                       "buildWorld3dStoryDnaBrief rescales to chosen targetDurationSec/totalParts and adds anti-leakage guard");
        }

        // 22. Upgrades: Step 1b/1c windowed DNA script enrichment + locked character reference sheets + uniform audio mastering
        {
            // 22a. Story DNA minimum-floor duration + Step 1b (A3 clarity) + Step 1c (B2 selective escalation)
            const QString enrichCliScript = workDir.absoluteFilePath(QStringLiteral("mock_dna_enrich_cli.py"));
            const QString enrichLogFile = workDir.absoluteFilePath(QStringLiteral("mock_dna_enrich_log.json"));
            QFile::remove(enrichLogFile);
            {
                QFile f(enrichCliScript);
                requireW3d(f.open(QIODevice::WriteOnly), "write mock_dna_enrich_cli.py");
                const QByteArray py =
                    "import json, os, sys\n"
                    "prompt = sys.stdin.read()\n"
                    "log_path = " + QJsonDocument(QJsonArray{enrichLogFile}).toJson(QJsonDocument::Compact).mid(1).chopped(1) + "\n"
                    "log = json.load(open(log_path)) if os.path.exists(log_path) else {'step1a': 0, 'step1b': 0, 'step1c': 0, 'saw_min_floor': False, 'saw_ctx': False}\n"
                    "if 'SURGICAL CLARITY & MOTIVATION COMPLETION PASS' in prompt:\n"
                    "    log['step1b'] += 1\n"
                    "    if 'STORY-WIDE CONTINUITY CONTEXT' in prompt:\n"
                    "        log['saw_ctx'] = True\n"
                    "    json.dump(log, open(log_path, 'w'))\n"
                    "    if '=== PART 4 ===' in prompt:\n"
                    "        print(json.dumps({'diagnostics': [{'part': 4, 'issue': 'Abrupt walkout', 'fix': 'Add breaking-point line'}],\n"
                    "                          'summary': 'Clarified Part 4 exit',\n"
                    "                          'completedScript': '=== PART 4 ===\\n\\nCLARA: \"You took my name off the tower and now want me to sign off on fake steel. I am done with this family, Dad.\"\\nVICTOR: \"You are walking out with one briefcase?\"\\nCLARA: \"Everything else here has strings attached.\"'}))\n"
                    "    else:\n"
                    "        print(json.dumps({'diagnostics': [{'part': 1, 'issue': 'Clipped science fair', 'fix': 'Spell out diagonal brace'}],\n"
                    "                          'summary': 'Clarified Parts 1-3',\n"
                    "                          'completedScript': '=== PART 1 ===\\n\\nVICTOR: \"Share credit tonight.\"\\nCLARA: \"You asked me to save this tower.\"\\nCAMILLE: \"I remember you embarrassing me in front of my whole class.\"\\nCLARA: \"The judges removed the diagonal brace and you could not rebuild it.\"\\n\\n=== PART 2 ===\\n\\nBEN: \"Meridian sent another offer.\"\\nCLARA: \"Keep it open for me.\"\\n\\n=== PART 3 ===\\n\\nCLARA: \"Who approved the replacement steel?\"\\nCAMILLE: \"Purchasing handled it while you were overseas.\"'}))\n"
                    "elif 'OPTIONAL SELECTIVE ESCALATION PASS' in prompt:\n"
                    "    log['step1c'] += 1\n"
                    "    json.dump(log, open(log_path, 'w'))\n"
                    "    if 'NEGATIVE_CONTROL_TIGHT' in prompt:\n"
                    "        print(json.dumps({'changed': False,\n"
                    "                          'candidates': [{'part': 1, 'tool': 'extra_humiliation', 'netValue': 4, 'decision': 'REJECT'}],\n"
                    "                          'summary': 'Already razor-tight; keep 0.',\n"
                    "                          'enrichedScript': ''}))\n"
                    "    elif '=== PART 4 ===' in prompt:\n"
                    "        print(json.dumps({'changed': True,\n"
                    "                          'candidates': [{'part': 4, 'tool': 'extra_humiliation', 'netValue': 10, 'decision': 'KEEP'},\n"
                    "                                         {'part': 4, 'tool': 'disturbing_delay', 'netValue': 4, 'decision': 'REJECT'}],\n"
                    "                          'summary': 'Added house-key slight',\n"
                    "                          'enrichedScript': '=== PART 4 ===\\n\\nCLARA: \"You took my name off the tower and now want me to sign off on fake steel. I am done with this family, Dad.\"\\nCAMILLE: \"Ben, get her house key and move the spare too.\"\\nVICTOR: \"You are walking out with one briefcase?\"\\nCLARA: \"Everything else here has strings attached.\"'}))\n"
                    "    else:\n"
                    "        print(json.dumps({'changed': False,\n"
                    "                          'candidates': [{'part': 1, 'tool': 'extra_humiliation', 'netValue': 5, 'decision': 'REJECT'}],\n"
                    "                          'summary': 'Parts 1-3 already tight.',\n"
                    "                          'enrichedScript': ''}))\n"
                    "elif 'SCRIPT RULES (STEP 1' in prompt:\n"
                    "    log['step1a'] += 1\n"
                    "    log['saw_min_floor'] = ('MINIMUM DURATION FLOOR' in prompt and 'NEVER exceed' not in prompt)\n"
                    "    json.dump(log, open(log_path, 'w'))\n"
                    "    print(json.dumps({'title': 'Tower Audit', 'hook': 'They stripped her name off the tower.', 'description': 'Drama',\n"
                    "                      'script': '=== PART 1 ===\\n\\nVICTOR: \"Share credit tonight.\"\\nCAMILLE: \"I cried in the bathroom.\"\\n\\n=== PART 2 ===\\n\\nBEN: \"Meridian sent an offer.\"\\n\\n=== PART 3 ===\\n\\nCLARA: \"Who approved the steel?\"\\n\\n=== PART 4 ===\\n\\nVICTOR: \"You are leaving with one briefcase?\"\\nCLARA: \"Yes.\"'}))\n"
                    "else:\n"
                    "    print(json.dumps({'ok': True}))\n";
                requireW3d(f.write(py) == py.size(), "write mock_dna_enrich_cli bytes");
            }
            NamedStubCli cliDnaEnrich(QStringLiteral("Mock DNA Enrich CLI"), enrichCliScript, false);

            const QDir enrichDir(workDir.absoluteFilePath(QStringLiteral("project_dna_enrichment")));
            enrichDir.mkpath(QStringLiteral("."));
            World3d::World3dProductionWorkflow wfEnrich;
            wfEnrich.setProjectDir(enrichDir.absolutePath());
            auto &es = wfEnrich.mutableState();
            es.config.idea = QStringLiteral("Clara Vance skyscraper structural engineer family drama.");
            es.config.sourceStoryTemplateId = QStringLiteral("tpl_dna_enrich");
            es.config.sourceStoryTemplateName = QStringLiteral("Family Betrayal DNA");
            es.config.storyTemplateDnaBrief = QStringLiteral("STORY DNA TEMPLATE: Family betrayal and structural audit comeback.");
            es.config.sourceTemplateDurationSec = 180;
            es.config.targetDurationSec = 180;
            es.config.totalParts = 4;
            es.config.enableFlashForwardBegins = true;
            es.config.threeDOnly = true;

            World3d::World3dProductionWorkflow::RunContext eCtx;
            eCtx.scriptCli = &cliDnaEnrich;
            const auto rEnrich = awaitW3d(wfEnrich.runStep1InitialScript(eCtx));
            requireW3d(rEnrich.ok, "Step 1a + 1b + 1c succeeded on Story DNA project");

            QFile lf(enrichLogFile);
            requireW3d(lf.open(QIODevice::ReadOnly), "read mock_dna_enrich_log.json");
            const QJsonObject eLog = QJsonDocument::fromJson(lf.readAll()).object();
            requireW3d(eLog.value(QStringLiteral("saw_min_floor")).toBool(),
                       "Story DNA Step 1 treats target duration as a MINIMUM floor (not a strict ceiling)");
            requireW3d(eLog.value(QStringLiteral("step1a")).toInt() == 1
                       && eLog.value(QStringLiteral("step1b")).toInt() == 2
                       && eLog.value(QStringLiteral("step1c")).toInt() == 2
                       && eLog.value(QStringLiteral("saw_ctx")).toBool(),
                       "4-part DNA script ran Step 1b & Step 1c across 2 part windows with story-wide continuity context");
            requireW3d(wfEnrich.state().initialScript.contains(QStringLiteral("I cried in the bathroom."))
                       && !wfEnrich.state().refinedScript.contains(QStringLiteral("I cried in the bathroom."))
                       && wfEnrich.state().refinedScript.contains(QStringLiteral("diagonal brace"))
                       && wfEnrich.state().refinedScript.contains(QStringLiteral("I am done with this family, Dad."))
                       && wfEnrich.state().refinedScript.contains(QStringLiteral("move the spare too.")),
                       "Step 1b clarity completion & Step 1c selective escalation enriched refinedScript while preserving initialScript");

            // Negative control: when Step 1c returns changed=false (KEEP 0), refinedScript remains 100% verbatim!
            const QString tightScript = QStringLiteral("=== PART 1 ===\n\nNADIA: \"NEGATIVE_CONTROL_TIGHT You left me outside in the snow.\"\n");
            wfEnrich.mutableState().refinedScript = tightScript;
            const auto rNeg = awaitW3d(wfEnrich.runStep1cSelectiveEscalation(eCtx));
            requireW3d(rNeg.ok && wfEnrich.state().refinedScript == tightScript,
                       "Step 1c negative control (KEEP 0 / changed=false) leaves an already-tight script completely untouched");

            // 22b. Locked canonical photorealistic character reference sheets in Step 7
            World3d::World3dCharacter refCh;
            refCh.id = QStringLiteral("clara");
            refCh.name = QStringLiteral("Clara Vance");
            refCh.referenceImagePath = QStringLiteral("/tmp/char_ref_clara.png");
            requireW3d(World3d::World3dCharacter::fromJson(refCh.toJson()).referenceImagePath == refCh.referenceImagePath,
                       "World3dCharacter::referenceImagePath round-trips in JSON");

            const QString refImgCliScript = workDir.absoluteFilePath(QStringLiteral("mock_char_ref_img_cli.py"));
            const QString refImgLogFile = workDir.absoluteFilePath(QStringLiteral("mock_char_ref_img_log.json"));
            QFile::remove(refImgLogFile);
            {
                QFile f(refImgCliScript);
                requireW3d(f.open(QIODevice::WriteOnly), "write mock_char_ref_img_cli.py");
                const QByteArray py =
                    "import base64, json, os, re, shutil, sys\n"
                    "prompt = sys.stdin.read()\n"
                    "log_path = " + QJsonDocument(QJsonArray{refImgLogFile}).toJson(QJsonDocument::Compact).mid(1).chopped(1) + "\n"
                    "log = json.load(open(log_path)) if os.path.exists(log_path) else {'sheets': [], 'frame_prompts': []}\n"
                    "m = re.search(r\"as exactly '([^']+\\.png)'\", prompt)\n"
                    "if m:\n"
                    "    fname = m.group(1)\n"
                    "    dst = os.path.join(os.getcwd(), fname)\n"
                    "    ref = re.search(r\"reference frame '([^']+\\.png)'\", prompt)\n"
                    "    if ref and os.path.exists(os.path.join(os.getcwd(), ref.group(1))):\n"
                    "        shutil.copyfile(os.path.join(os.getcwd(), ref.group(1)), dst)\n"
                    "        log['frame_prompts'].append({'file': fname, 'prompt': prompt})\n"
                    "    else:\n"
                    "        png_1x1 = base64.b64decode('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==')\n"
                    "        open(dst, 'wb').write(png_1x1)\n"
                    "        log['sheets'].append(fname)\n"
                    "    json.dump(log, open(log_path, 'w'))\n"
                    "    print(fname)\n";
                requireW3d(f.write(py) == py.size(), "write mock_char_ref_img_cli bytes");
            }
            NamedStubCli cliRefImg(QStringLiteral("Mock CharRef Img CLI"), refImgCliScript, true);

            const QDir crDir(workDir.absoluteFilePath(QStringLiteral("project_char_ref_sheets")));
            crDir.mkpath(QStringLiteral("."));
            World3d::World3dProductionWorkflow wfCr;
            wfCr.setProjectDir(crDir.absolutePath());
            auto &cs = wfCr.mutableState();
            cs.config.idea = QStringLiteral("Character identity lock test");
            cs.config.styleId = QStringLiteral("realistic");
            cs.config.threeDOnly = false;
            cs.config.humanValidate3dFirst = false;
            cs.config.useNativeFlowAudio = false;
            cs.config.videoGeneratorIds = {genFlow.getId()};
            cs.config.preferredFaceVideoGeneratorId.clear();
            cs.config.policyFallbackCliName.clear();
            World3d::World3dCharacter chClara;
            chClara.id = QStringLiteral("clara"); chClara.name = QStringLiteral("Clara Vance");
            chClara.role = QStringLiteral("heroine"); chClara.gender = QStringLiteral("female");
            chClara.appearance = QStringLiteral("Early 30s woman, dark chestnut hair in sleek low bun");
            chClara.baseOutfit = QStringLiteral("Midnight-blue floor-length satin evening gown");
            World3d::World3dCharacter chBen;
            chBen.id = QStringLiteral("ben"); chBen.name = QStringLiteral("Ben Vance");
            chBen.role = QStringLiteral("supporting"); chBen.gender = QStringLiteral("male");
            chBen.appearance = QStringLiteral("Mid-30s man, short brown hair, clean-shaven");
            chBen.baseOutfit = QStringLiteral("Charcoal tuxedo with black silk bow tie");
            cs.characters << chClara << chBen;
            World3d::World3dLocation crLoc;
            crLoc.id = QStringLiteral("ballroom"); crLoc.name = QStringLiteral("Gala Ballroom");
            cs.locations << crLoc;
            World3d::World3dScene crS1;
            crS1.sceneId = QStringLiteral("cr_s1"); crS1.partNumber = 1; crS1.locationId = crLoc.id;
            crS1.clipType = QStringLiteral("dialogue"); crS1.targetDurationSec = 3.0;
            crS1.hasPeople = true; crS1.characterIds = {chClara.id, chBen.id};
            crS1.speakerId = chClara.id; crS1.listenerId = chBen.id;
            crS1.dialogueText = QStringLiteral("Ben, look at the steel invoices.");
            crS1.cameraShot = QStringLiteral("wide two-shot");
            crS1.actionSummary = QStringLiteral("Clara and Ben stand facing each other in the ballroom.");
            crS1.visualDescription = QStringLiteral("Two-shot of Clara and Ben under warm chandeliers.");
            World3d::World3dScene crS2 = crS1;
            crS2.sceneId = QStringLiteral("cr_s2"); crS2.speakerId = chBen.id; crS2.listenerId = chClara.id;
            crS2.dialogueText = QStringLiteral("I am canceling the tour tonight.");
            cs.scenes << crS1 << crS2;

            World3d::World3dProductionWorkflow::RunContext crCtx = ctx;
            crCtx.imageRegenCli = &cliRefImg;
            crCtx.enableGeminiWebImageFallback = false;
            requireW3d(awaitW3d(wfCr.runStep6Render3dWorld(crCtx)).ok, "Step 6 ok for character ref sheet test");
            requireW3d(awaitW3d(wfCr.runStep7To9StyledVideoAndQa(crCtx)).ok, "Step 7 ok for character ref sheet test");
            requireW3d(wfCr.loadManifest()
                       && !wfCr.state().characters[0].referenceImagePath.isEmpty()
                       && QFileInfo::exists(wfCr.state().characters[0].referenceImagePath)
                       && !wfCr.state().characters[1].referenceImagePath.isEmpty()
                       && QFileInfo::exists(wfCr.state().characters[1].referenceImagePath),
                       "Canonical char_ref_<id>.png reference sheets generated and persisted for both recurring leads");

            QFile crLogF(refImgLogFile);
            requireW3d(crLogF.open(QIODevice::ReadOnly), "read mock_char_ref_img_log.json");
            const QJsonObject crLog = QJsonDocument::fromJson(crLogF.readAll()).object();
            const QJsonArray generatedSheets = crLog.value(QStringLiteral("sheets")).toArray();
            requireW3d(generatedSheets.size() == 2,
                       "Generated exactly 1 canonical portrait+outfit reference sheet per recurring character");
            bool sawBothLockedRefsOnFrame = false;
            for (const QJsonValue &fv : crLog.value(QStringLiteral("frame_prompts")).toArray())
            {
                const QString fp = fv.toObject().value(QStringLiteral("prompt")).toString();
                if (fp.contains(QStringLiteral("CHARACTER IDENTITY REFERENCE IMAGES"))
                    && fp.contains(QStringLiteral("char_ref_clara.png"))
                    && fp.contains(QStringLiteral("char_ref_ben.png")))
                {
                    sawBothLockedRefsOnFrame = true;
                }
            }
            requireW3d(sawBothLockedRefsOnFrame,
                       "Step 7 frame regeneration attaches BOTH recurring characters' locked reference sheets to frame prompts");

            // Invalidating one scene's styled frames & re-running Step 7 MUST reuse saved sheets without regenerating!
            wfCr.mutableState().scenes[0].state = QStringLiteral("3D_READY");
            wfCr.mutableState().scenes[0].styledStartImagePath.clear();
            wfCr.mutableState().scenes[0].styledEndImagePath.clear();
            wfCr.mutableState().scenes[0].finalClipPath.clear();
            requireW3d(awaitW3d(wfCr.runStep7To9StyledVideoAndQa(crCtx)).ok, "Re-running Step 7 succeeds");
            QFile crLogF2(refImgLogFile);
            requireW3d(crLogF2.open(QIODevice::ReadOnly), "re-read mock_char_ref_img_log.json");
            requireW3d(QJsonDocument::fromJson(crLogF2.readAll()).object().value(QStringLiteral("sheets")).toArray().size() == 2,
                       "Existing locked character reference sheets are reused without regenerating on resume");

            // 22c. Uniform audio mastering (loudness normalization + optional speech-ducked ambient score bed)
            const QDir mastDir(workDir.absoluteFilePath(QStringLiteral("audio_mastering_check")));
            mastDir.mkpath(QStringLiteral("."));
            const QString quietClip = mastDir.absoluteFilePath(QStringLiteral("quiet_cut.mp4"));
            const QString loudClip = mastDir.absoluteFilePath(QStringLiteral("loud_cut.mp4"));
            const QString rawMerged = mastDir.absoluteFilePath(QStringLiteral("raw_merged.mp4"));
            const QString masteredWithBed = mastDir.absoluteFilePath(QStringLiteral("mastered_bed.mp4"));
            const QString masteredPlain = mastDir.absoluteFilePath(QStringLiteral("mastered_plain.mp4"));
            const QString bedWav = mastDir.absoluteFilePath(QStringLiteral("bed.wav"));
            const QString ffmpegExe = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
            auto makeAvClip = [&](const QString &dst, const QString &audioExpr, const QString &col) {
                QProcess ff;
                ff.start(ffmpegExe, {
                    QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"),
                    QStringLiteral("-f"), QStringLiteral("lavfi"),
                    QStringLiteral("-i"), QStringLiteral("color=c=%1:s=160x288:d=1.6:r=15").arg(col),
                    QStringLiteral("-f"), QStringLiteral("lavfi"),
                    QStringLiteral("-i"), audioExpr,
                    QStringLiteral("-t"), QStringLiteral("1.6"),
                    QStringLiteral("-c:v"), QStringLiteral("libx264"), QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
                    QStringLiteral("-c:a"), QStringLiteral("aac"), QStringLiteral("-ar"), QStringLiteral("48000"),
                    QStringLiteral("-ac"), QStringLiteral("2"),
                    dst
                });
                requireW3d(ff.waitForFinished(15000) && ff.exitCode() == 0 && QFileInfo::exists(dst),
                           "synthesize audio-mastering test clip");
            };
            makeAvClip(quietClip, QStringLiteral("sine=frequency=320:sample_rate=48000,volume=0.05"), QStringLiteral("navy"));
            makeAvClip(loudClip, QStringLiteral("sine=frequency=440:sample_rate=48000,volume=0.80"), QStringLiteral("maroon"));
            const auto rawMergeRes = awaitW3d(VideoClipProcessing::merge({quietClip, loudClip}, rawMerged));
            requireW3d(rawMergeRes.error.isEmpty() && QFileInfo::exists(rawMerged),
                       "merge clips before audio mastering");

            QString scoreErr;
            QList<UpgradeOverlayComposer::MoodSegment> segs{{0.0, 4.0, QStringLiteral("tension")}};
            requireW3d(UpgradeOverlayComposer::synthesizeDramaScore(
                           QStringLiteral("dramabox_cinematic"), 4.0, segs, bedWav, &scoreErr)
                       && QFileInfo::exists(bedWav),
                       "synthesize drama score bed for mastering test");

            const auto mBed = awaitW3d(VideoClipProcessing::masterDialogAudio(rawMerged, masteredWithBed, bedWav, 0.055));
            requireW3d(mBed.error.isEmpty() && QFileInfo::exists(masteredWithBed),
                       "masterDialogAudio with ducked score bed succeeded: " + mBed.error.toStdString());
            const auto metaBed = awaitW3d(VideoClipProcessing::probeMetadata(masteredWithBed));
            requireW3d(metaBed.error.isEmpty() && metaBed.hasAudio
                       && metaBed.width == 160 && metaBed.height == 288 && metaBed.durationSec >= 2.8,
                       "Mastered MP4 with ducked bed preserved lossless video stream and stereo AAC audio");

            const auto mPlain = awaitW3d(VideoClipProcessing::masterDialogAudio(rawMerged, masteredPlain));
            requireW3d(mPlain.error.isEmpty() && QFileInfo::exists(masteredPlain),
                       "masterDialogAudio without score bed succeeded: " + mPlain.error.toStdString());
            const auto metaPlain = awaitW3d(VideoClipProcessing::probeMetadata(masteredPlain));
            requireW3d(metaPlain.error.isEmpty() && metaPlain.hasAudio
                       && metaPlain.width == 160 && metaPlain.height == 288 && metaPlain.durationSec >= 2.8,
                       "Mastered MP4 without bed preserved lossless video stream and normalized AAC audio");
        }
    }

    qunsetenv("QS_WORLD3D_ALLOW_SYNTH_VOICE_FALLBACK");
    std::cout << "World3d checks passed: PDF psychology, voice lock, 9-step workflow, alternation, QA TRIM_END, escalation journal, 3D-only lock, Grok CLI + preferred face + policy fallback, scene insert & publishing.\n";
}
