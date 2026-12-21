#include "AbstractCli.h"
#include "gui/MainWindow.h"
#include "gui/panes/PaneVideoStoryTemplate.h"
#include "model/storytemplates/SrtParser.h"
#include "model/storytemplates/VideoStoryExtractor.h"
#include "model/storytemplates/VideoStoryTemplate.h"
#include "model/storytemplates/VideoStoryTemplateStore.h"
#include "model/videogen/VideoClipProcessing.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QStandardPaths>
#include <QTreeWidget>

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace
{

void requireCheck(bool condition, const std::string &message)
{
    if (!condition)
    {
        throw std::runtime_error("StoryTemplate check failed: " + message);
    }
}

template <typename T>
T awaitTask(QCoro::Task<T> task)
{
    bool finished = false;
    T value{};
    auto wrapper = [&]() -> QCoro::Task<void> {
        value = co_await task;
        finished = true;
    };
    auto running = wrapper();
    QElapsedTimer timer;
    timer.start();
    while (!finished && timer.elapsed() < 60000)
    {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    requireCheck(finished, "async coroutine timed out");
    return value;
}

// Deterministic mock CLI that prints a prepared JSON payload via python3.
class FakeStoryTemplateCli final : public AbstractCli
{
public:
    explicit FakeStoryTemplateCli(QString name, QString jsonResponse)
        : m_name(std::move(name))
        , m_jsonResponse(std::move(jsonResponse))
    {
    }

    QString getName() const override { return m_name; }
    QString getDescription() const override { return QStringLiteral("Fake CLI for offline story template tests"); }
    bool canGenSvg() const override { return false; }
    bool canGenImages() const override { return false; }
    bool canGenVideosFromText() const override { return false; }
    bool canGenVideoFromImages() const override { return false; }
    QString getExecutable() const override { return QStringLiteral("python3"); }
    bool promptViaStdin() const override { return false; }
    QStringList promptArgs() const override
    {
        // Ignore the prompt argument ('-') and print our deterministic JSON response to stdout.
        return {
            QStringLiteral("-c"),
            QStringLiteral("import sys; print(sys.argv[1])"),
            m_jsonResponse,
            QStringLiteral("-")
        };
    }

private:
    QString m_name;
    QString m_jsonResponse;
};

bool createSyntheticMultiShotVideo(const QString &outputPath)
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
    {
        return false;
    }
    // 3 sharp camera cuts: 1.5s red -> 1.5s blue -> 1.5s bright yellow with 440Hz tone (4.5s total).
    QProcess proc;
    proc.start(ffmpeg, {
        QStringLiteral("-y"),
        QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("color=c=red:s=160x120:r=15:d=1.5"),
        QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("color=c=blue:s=160x120:r=15:d=1.5"),
        QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("color=c=yellow:s=160x120:r=15:d=1.5"),
        QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("sine=frequency=440:duration=4.5"),
        QStringLiteral("-filter_complex"), QStringLiteral("[0:v][1:v][2:v]concat=n=3:v=1:a=0[v]"),
        QStringLiteral("-map"), QStringLiteral("[v]"),
        QStringLiteral("-map"), QStringLiteral("3:a"),
        QStringLiteral("-c:v"), QStringLiteral("libx264"),
        QStringLiteral("-threads:v"), QStringLiteral("2"),
        QStringLiteral("-preset"), QStringLiteral("ultrafast"),
        QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
        QStringLiteral("-c:a"), QStringLiteral("aac"),
        outputPath
    });
    return proc.waitForFinished(30000) && proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0
        && QFileInfo::exists(outputPath);
}

} // namespace

void checkVideoStoryTemplates(const QDir &root)
{
    using namespace StoryTemplates;

    // 1. SrtParser parsing, BOM/HTML cleanup, round-trip, and proportional shot slicing
    {
        const QString rawSrt = QString::fromUtf8("\xEF\xBB\xBF") + QStringLiteral(
            "1\r\n"
            "00:00:00,000 --> 00:00:03,000\r\n"
            "<i>I never expected</i>\r\n"
            "this to actually work.\r\n\r\n"
            "2\n"
            "00:00:03.000 --> 00:00:04.500\n"
            "Watch what happens next!\n");
        QString err;
        const auto cues = SrtParser::parse(rawSrt, &err);
        requireCheck(err.isEmpty() && cues.size() == 2, "SRT parsed 2 cues");
        requireCheck(cues[0].text == QStringLiteral("I never expected this to actually work."),
                     "SRT cleaned HTML and joined lines");
        requireCheck(std::abs(cues[1].startSec - 3.0) < 0.01 && std::abs(cues[1].endSec - 4.5) < 0.01,
                     "SRT parsed dot milliseconds");

        // Cue 1 spans across a camera cut at 1.5s -> proportional split without duplicating words.
        const QString sliceA = SrtParser::transcriptForRange(cues, 0.0, 1.5);
        const QString sliceB = SrtParser::transcriptForRange(cues, 1.5, 3.0);
        const QString sliceC = SrtParser::transcriptForRange(cues, 3.0, 4.5);
        requireCheck((sliceA + QLatin1Char(' ') + sliceB).simplified() == cues[0].text,
                     "proportional word slicing preserves full phrase across mid-phrase cut");
        requireCheck(sliceC == QStringLiteral("Watch what happens next!"),
                     "exact second cue maps to third shot");

        const QString roundTrip = SrtParser::toSrt(cues);
        const auto reparsed = SrtParser::parse(roundTrip);
        requireCheck(reparsed.size() == 2 && reparsed[0].text == cues[0].text && reparsed[1].text == cues[1].text,
                     "SRT export/reparse round-trip");
    }

    // 2. Preset normalization & structural editing (split, promote, join, merge, delete)
    {
        requireCheck(VideoStoryTemplate::normalizePreset(QStringLiteral("cu"),
                                                         VideoStoryTemplate::viewKindPresets())
                         == QStringLiteral("Close-Up (CU)"),
                     "short code preset normalization");
        requireCheck(VideoStoryTemplate::normalizePreset(QStringLiteral("Custom Dutch Tilt"),
                                                         VideoStoryTemplate::viewKindPresets())
                         == QStringLiteral("Custom Dutch Tilt"),
                     "custom preset preserved");

        VideoStoryTemplate tpl;
        tpl.id = QStringLiteral("unit-tpl");
        tpl.name = QStringLiteral("Unit Template");
        tpl.durationSec = 4.5;

        StoryTemplateScene sc1;
        StoryTemplateSubscene a;
        a.startSec = 0.0;
        a.endSec = 1.5;
        a.transcript = QStringLiteral("I never expected");
        a.emotionalGoal = QStringLiteral("Curiosity");
        StoryTemplateSubscene b;
        b.startSec = 1.5;
        b.endSec = 3.0;
        b.transcript = QStringLiteral("this to work.");
        b.emotionalGoal = QStringLiteral("Surprise / Twist");
        sc1.subscenes << a << b;

        StoryTemplateScene sc2;
        StoryTemplateSubscene c;
        c.startSec = 3.0;
        c.endSec = 4.5;
        c.transcript = QStringLiteral("Watch this!");
        c.emotionalGoal = QStringLiteral("Triumph / Pride");
        sc2.subscenes << c;

        tpl.scenes << sc1 << sc2;
        tpl.reindexAndSyncBounds(true);

        requireCheck(tpl.scenes[0].id == QStringLiteral("S01") && tpl.scenes[0].subscenes[1].id == QStringLiteral("S01.2"),
                     "scene/subscene IDs indexed");
        requireCheck(tpl.scenes[0].phraseTranscript == QStringLiteral("I never expected this to work."),
                     "scene phrase combines subscene transcripts");

        int ns = -1, nsub = -1;
        requireCheck(tpl.promoteSubsceneToNewScene(0, 1, &ns, &nsub), "promote subscene to new scene");
        requireCheck(tpl.scenes.size() == 3 && ns == 1 && nsub == 0, "promoted scene count is 3");

        requireCheck(tpl.joinSubsceneWithPreviousScene(1, 0, &ns, &nsub), "join subscene back to previous scene");
        requireCheck(tpl.scenes.size() == 2 && tpl.scenes[0].subscenes.size() == 2, "joined back to 2 scenes");

        requireCheck(tpl.splitSubsceneAt(1, 0, 3.75, &ns, &nsub), "split subscene at timestamp");
        requireCheck(tpl.scenes[1].subscenes.size() == 2
                     && std::abs(tpl.scenes[1].subscenes[0].endSec - 3.75) < 0.01
                     && std::abs(tpl.scenes[1].subscenes[1].startSec - 3.75) < 0.01,
                     "split timestamps contiguous");

        requireCheck(tpl.mergeSubsceneWithPrevious(1, 1, &ns, &nsub), "merge split subscenes back");
        requireCheck(tpl.scenes[1].subscenes.size() == 1
                     && std::abs(tpl.scenes[1].subscenes[0].endSec - 4.5) < 0.01,
                     "merged subscene restores full span");

        const VideoStoryTemplate roundTripped = VideoStoryTemplate::fromJson(tpl.toJson());
        requireCheck(roundTripped.scenes.size() == 2 && roundTripped.totalSubsceneCount() == 3,
                     "VideoStoryTemplate JSON round-trip");
    }

    // 3. FFmpeg synthetic 3-shot detection + VideoStoryExtractor + Store + Pane UI smoke check
    const QDir workDir(root.absoluteFilePath(QStringLiteral("story_template_test_ws")));
    QDir().mkpath(workDir.absolutePath());
    const QString synthVideo = workDir.absoluteFilePath(QStringLiteral("synth_3shots.mp4"));
    const QString synthSrt = workDir.absoluteFilePath(QStringLiteral("synth_3shots.srt"));

    requireCheck(createSyntheticMultiShotVideo(synthVideo), "created synthetic 3-shot test video with ffmpeg");
    {
        QFile f(synthSrt);
        requireCheck(f.open(QIODevice::WriteOnly), "write synthetic srt");
        f.write("1\n00:00:00,000 --> 00:00:03,000\nI never expected this to actually work.\n\n"
                "2\n00:00:03,000 --> 00:00:04,500\nWatch what happens next!\n");
        f.close();
    }

    // Verify FFmpeg deterministic camera cut detection finds the 3 color cuts
    const auto cuts = awaitTask(VideoClipProcessing::detectCameraCuts(synthVideo, 0.25, 0.35));
    requireCheck(cuts.error.isEmpty() && cuts.shots.size() == 3,
                 "FFmpeg detected 3 camera cuts on synthetic 3-color video (got "
                     + std::to_string(cuts.shots.size()) + ")");
    requireCheck(cuts.metadata.hasAudio && cuts.metadata.durationSec > 4.0,
                 "FFprobe detected video metadata and audio");

    // End-to-end VideoStoryExtractor with FakeStoryTemplateCli
    const QString fakeCliJson = QStringLiteral(R"JSON({
      "audioTranscribed": true,
      "language": "English",
      "overallSummary": "Three-beat visual hook and payoff.",
      "emotionalArcSummary": "Curiosity -> Surprise -> Triumph",
      "scenes": [
        {
          "title": "Opening Hook Phrase",
          "phraseTranscript": "I never expected this to actually work.",
          "emotionalGoal": "Curiosity",
          "emotionalGoalNote": "Draws viewer in with skepticism across a quick angle switch.",
          "sceneKind": "Hook",
          "subscenes": [
            {
              "startSec": 0.0,
              "endSec": 1.5,
              "transcript": "I never expected",
              "emotionalGoal": "Curiosity",
              "emotionalGoalNote": "Sets up doubt",
              "speechKind": "On-camera dialogue",
              "speaker": "Protagonist",
              "speechTone": "skeptical",
              "sceneKind": "Hook",
              "actionSummary": "Red frame intro",
              "viewKind": "Close-Up (CU)",
              "cameraMotion": "Handheld",
              "subjectsDescription": "Speaker facing camera",
              "backgroundDescription": "Red studio wall"
            },
            {
              "startSec": 1.5,
              "endSec": 3.0,
              "transcript": "this to actually work.",
              "emotionalGoal": "Surprise / Twist",
              "emotionalGoalNote": "Camera cuts mid-phrase to emphasize disbelief",
              "speechKind": "On-camera dialogue",
              "speaker": "Protagonist",
              "speechTone": "surprised",
              "sceneKind": "Reaction",
              "actionSummary": "Blue frame angle cut",
              "viewKind": "Medium Shot (MS)",
              "cameraMotion": "Static",
              "subjectsDescription": "Speaker gesturing",
              "backgroundDescription": "Blue studio wall"
            }
          ]
        },
        {
          "title": "Payoff Line",
          "phraseTranscript": "Watch what happens next!",
          "emotionalGoal": "Triumph / Pride",
          "emotionalGoalNote": "Confident reveal",
          "sceneKind": "Transformation / Reveal",
          "subscenes": [
            {
              "startSec": 3.0,
              "endSec": 4.5,
              "transcript": "Watch what happens next!",
              "emotionalGoal": "Triumph / Pride",
              "emotionalGoalNote": "Payoff moment",
              "speechKind": "Direct-to-camera address",
              "speaker": "Protagonist",
              "speechTone": "excited",
              "sceneKind": "Transformation / Reveal",
              "actionSummary": "Yellow frame payoff",
              "viewKind": "Wide / Establishing (WS)",
              "cameraMotion": "Push-in / Zoom in",
              "subjectsDescription": "Full figure smiling",
              "backgroundDescription": "Bright yellow backdrop"
            }
          ]
        }
      ]
    })JSON");

    FakeStoryTemplateCli fakeCli(QStringLiteral("FakeGeminiCli"), fakeCliJson);
    VideoStoryTemplateStore store(workDir.absolutePath());
    VideoStoryExtractor extractor(&store);

    ExtractionOptions opts;
    opts.sourceVideoPath = synthVideo;
    opts.importedSrtPath = synthSrt;
    opts.sceneThreshold = 0.25;

    const auto extractRes = awaitTask(extractor.extract(opts, &fakeCli));
    requireCheck(extractRes.ok && !extractRes.usedFallbackWithoutCli,
                 "VideoStoryExtractor succeeded with fake CLI: " + extractRes.errorMessage.toStdString());
    requireCheck(extractRes.storyTemplate.scenes.size() == 2, "extracted 2 scenes");
    requireCheck(extractRes.storyTemplate.scenes[0].subscenes.size() == 2,
                 "scene 1 grouped 2 camera-cut subscenes sharing one phrase");
    requireCheck(extractRes.storyTemplate.scenes[1].subscenes.size() == 1,
                 "scene 2 started new scene on new phrase");
    requireCheck(extractRes.storyTemplate.transcriptSource == QStringLiteral("srt"),
                 "imported SRT recorded as transcript source");

    // Closing a pane destroys its extractor even while FFmpeg is still running.
    {
        auto pending = extractRes.storyTemplate;
        pending.scenes[0].subscenes[0].startFrameRelPath.clear();
        auto *slicer = new VideoStoryExtractor(&store);
        auto job = slicer->ensureClipsAndKeyframes(pending);
        delete slicer;
        requireCheck(!awaitTask(std::move(job)), "clip slicing stops safely after pane destruction");
    }

    // Verify background clip & keyframe slicing produces real files on disk
    const bool sliced = awaitTask(extractor.ensureClipsAndKeyframes(extractRes.storyTemplate));
    requireCheck(sliced, "background clip slicer generated missing small clips");
    const QDir tplDir = store.templateDir(extractRes.storyTemplate.id);
    requireCheck(QFileInfo::exists(tplDir.absoluteFilePath(QStringLiteral("clips/S01_01.mp4"))),
                 "small clip S01_01.mp4 exists");
    requireCheck(QFileInfo::exists(tplDir.absoluteFilePath(QStringLiteral("clips/S01_02.mp4"))),
                 "small clip S01_02.mp4 exists");
    requireCheck(QFileInfo::exists(tplDir.absoluteFilePath(QStringLiteral("clips/S02_01.mp4"))),
                 "small clip S02_01.mp4 exists");

    // 4. PaneVideoStoryTemplate widget smoke test (tree, CLI combo, live edits, 1-click promote/undo)
    {
        PaneVideoStoryTemplate pane(&store, {&fakeCli});
        auto *comboCli = pane.findChild<QComboBox *>(QStringLiteral("comboStoryTemplateCli"));
        auto *tree = pane.findChild<QTreeWidget *>(QStringLiteral("treeVideoStoryScenes"));
        auto *btnPromote = pane.findChild<QPushButton *>(QStringLiteral("buttonPromoteScene"));
        auto *btnUndo = pane.findChild<QPushButton *>(QStringLiteral("buttonUndoTemplate"));
        auto *editTranscript = pane.findChild<QPlainTextEdit *>(QStringLiteral("editInspectorTranscript"));

        requireCheck(comboCli && comboCli->count() == 1 && comboCli->currentText() == QStringLiteral("FakeGeminiCli"),
                     "top CLI combo box populated");
        requireCheck(tree && tree->topLevelItemCount() == 2, "tree shows 2 scenes");
        requireCheck(tree->topLevelItem(0)->childCount() == 2 && tree->topLevelItem(1)->childCount() == 1,
                     "tree shows 2+1 subscenes");

        // Select S01.2 and edit its transcript live -> updates tree row without rebuilding
        tree->setCurrentItem(tree->topLevelItem(0)->child(1));
        QCoreApplication::processEvents();
        requireCheck(editTranscript && editTranscript->toPlainText() == QStringLiteral("this to actually work."),
                     "inspector loaded selected subscene transcript");
        editTranscript->setPlainText(QStringLiteral("this to really work."));
        QCoreApplication::processEvents();
        requireCheck(tree->topLevelItem(0)->child(1)->text(3) == QStringLiteral("this to really work."),
                     "live inspector edit updates tree cell immediately");

        // One-click promote S01.2 to new scene -> 3 scenes; one-click Undo -> back to 2 scenes
        requireCheck(btnPromote && btnPromote->isEnabled(), "Promote button enabled on S01.2");
        btnPromote->click();
        QCoreApplication::processEvents();
        requireCheck(tree->topLevelItemCount() == 3, "Promote created 3rd scene without confirmation modal");

        requireCheck(btnUndo && btnUndo->isEnabled(), "Undo enabled after structural edit");
        btnUndo->click();
        QCoreApplication::processEvents();
        requireCheck(tree->topLevelItemCount() == 2, "Undo restored 2 scenes cleanly");

        const QSize paneMin = pane.minimumSizeHint();
        requireCheck(paneMin.width() <= 1050 && paneMin.height() <= 700,
                     "PaneVideoStoryTemplate keeps compact minimumSizeHint ("
                         + std::to_string(paneMin.width()) + "x" + std::to_string(paneMin.height()) + ")");
    }

    // Verify MainWindow with the new tab still fits inside standard desktop screens (<= 1220x780)
    {
        MainWindow mw;
        mw.show();
        QCoreApplication::processEvents();
        const QSize mwMin = mw.minimumSizeHint();
        requireCheck(mwMin.width() <= 1220 && mwMin.height() <= 780,
                     "MainWindow minimumSizeHint fits <= 1220x780 (got "
                         + std::to_string(mwMin.width()) + "x" + std::to_string(mwMin.height()) + ")");
    }

    // Store delete cleanup check
    requireCheck(store.deleteTemplate(extractRes.storyTemplate.id), "store deleted template cleanly");
    requireCheck(store.listTemplates().isEmpty(), "template list empty after delete");

    std::cout << "Video story template checks passed: SRT parser, model edits, FFmpeg cut/clip slicing, CLI extraction & UI.\n";
}
