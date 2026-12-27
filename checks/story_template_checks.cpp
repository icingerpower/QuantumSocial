#include "AbstractCli.h"
#include "CliCodex.h"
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
#include <QEventLoop>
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
#include <QTimer>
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
T awaitTask(QCoro::Task<T> task, qint64 timeoutMs = 60000)
{
    bool finished = false;
    T value{};
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    auto wrapper = [&]() -> QCoro::Task<void> {
        value = co_await task;
        finished = true;
        loop.quit();
    };
    auto running = wrapper();
    if (!finished)
    {
        timer.start(int(qMin<qint64>(timeoutMs, INT_MAX)));
        loop.exec();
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

// Deterministic mock CLI that returns a sequence of prepared JSON payloads
// (used to test multi-stage workflows such as Stage 1 Architect -> Stage 2 Director).
class SequencedStoryTemplateCli final : public AbstractCli
{
public:
    explicit SequencedStoryTemplateCli(QString name, QStringList responses, QString stateFilePath)
        : m_name(std::move(name))
        , m_responses(std::move(responses))
        , m_stateFilePath(std::move(stateFilePath))
    {
        QFile::remove(m_stateFilePath);
    }

    int invocationCount() const
    {
        QFile f(m_stateFilePath);
        if (!f.open(QIODevice::ReadOnly))
        {
            return 0;
        }
        return QString::fromUtf8(f.readAll()).trimmed().toInt();
    }

    QString getName() const override { return m_name; }
    QString getDescription() const override { return QStringLiteral("Sequenced mock CLI for multi-stage story template tests"); }
    bool canGenSvg() const override { return false; }
    bool canGenImages() const override { return false; }
    bool canGenVideosFromText() const override { return false; }
    bool canGenVideoFromImages() const override { return false; }
    QString getExecutable() const override { return QStringLiteral("python3"); }
    bool promptViaStdin() const override { return false; }
    QStringList promptArgs() const override
    {
        QJsonArray arr;
        for (const QString &r : m_responses)
        {
            arr.append(r);
        }
        const QString payloadJson = QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
        const QString pyCode = QStringLiteral(
            "import json, os, sys\n"
            "state_path, payloads_json = sys.argv[1], sys.argv[2]\n"
            "idx = 0\n"
            "if os.path.exists(state_path):\n"
            "    with open(state_path, 'r', encoding='utf-8') as f:\n"
            "        idx = int(f.read().strip() or '0')\n"
            "payloads = json.loads(payloads_json)\n"
            "out = payloads[min(idx, len(payloads) - 1)]\n"
            "with open(state_path, 'w', encoding='utf-8') as f:\n"
            "    f.write(str(idx + 1))\n"
            "print(out)\n");
        return {
            QStringLiteral("-c"),
            pyCode,
            m_stateFilePath,
            payloadJson,
            QStringLiteral("-")
        };
    }

private:
    QString m_name;
    QStringList m_responses;
    QString m_stateFilePath;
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

    // Optional live Story DNA extraction runner (only when QS_LIVE_STORY_DNA_REQUEST is set).
    const QString liveReqPath = qEnvironmentVariable("QS_LIVE_STORY_DNA_REQUEST").trimmed();
    if (!liveReqPath.isEmpty())
    {
        QFile rf(liveReqPath);
        requireCheck(rf.open(QIODevice::ReadOnly), "open QS_LIVE_STORY_DNA_REQUEST file");
        const QJsonObject req = QJsonDocument::fromJson(rf.readAll()).object();
        const QString storeRoot = req.value(QStringLiteral("storeWorkingDir")).toString();
        requireCheck(!storeRoot.isEmpty(), "storeWorkingDir required");
        QDir().mkpath(storeRoot);

        VideoStoryTemplateStore liveStore(storeRoot);
        VideoStoryExtractor liveExtractor(&liveStore);
        QObject::connect(&liveExtractor, &VideoStoryExtractor::progressChanged,
                         [](int pct, const QString &msg) {
                             std::cout << "[" << pct << "%] " << msg.toStdString() << '\n' << std::flush;
                         });

        ExtractionOptions opts;
        opts.subtitleOnlyMode = true;
        opts.importedSrtPath = req.value(QStringLiteral("srtPath")).toString();
        opts.customTemplateName = req.value(QStringLiteral("templateName")).toString();
        opts.sourceUrl = req.value(QStringLiteral("sourceUrl")).toString();
        opts.sourceContextHint = req.value(QStringLiteral("sourceContextHint")).toString();
        opts.suggestedPartCountHint = req.value(QStringLiteral("suggestedPartCountHint")).toInt(0);

        const QString reqCliName = req.value(QStringLiteral("cliName")).toString().trimmed();
        AbstractCli *liveCli = !reqCliName.isEmpty()
            ? AbstractCli::findByName(reqCliName, true)
            : AbstractCli::findByName(QStringLiteral("Codex - GPT-6.3-Astra (High)"), true);
        CliCodex fallbackCodex(QStringLiteral("gpt-6.3-astra"), QStringLiteral("GPT-6.3-Astra"), QStringLiteral("high"));
        if (!liveCli)
        {
            liveCli = &fallbackCodex;
        }
        std::cout << "Using DNA CLI: " << liveCli->getName().toStdString() << '\n' << std::flush;
        const auto res = awaitTask(liveExtractor.extract(opts, liveCli), 600000);
        requireCheck(res.ok && !res.usedFallbackWithoutCli,
                     "live Story DNA extraction with CliCodex failed: "
                         + res.errorMessage.toStdString() + " / " + res.warningMessage.toStdString());

        const auto &tpl = res.storyTemplate;
        const QString savedJsonPath = liveStore.templateJsonPath(tpl.id);
        std::cout << "LIVE_STORY_DNA_OK\n"
                  << "templateId=" << tpl.id.toStdString() << "\n"
                  << "savedJsonPath=" << savedJsonPath.toStdString() << "\n"
                  << "scenes=" << tpl.scenes.size() << "\n"
                  << "subscenes=" << tpl.totalSubsceneCount() << "\n"
                  << "durationSec=" << tpl.durationSec << "\n"
                  << "socialNeedId=" << tpl.socialNeedId.toStdString() << "\n"
                  << "narrativeMechanismId=" << tpl.narrativeMechanismId.toStdString() << "\n"
                  << "suggestedPartCount=" << tpl.suggestedPartCount << "\n"
                  << "sourceUrl=" << tpl.sourceUrl.toStdString() << "\n"
                  << std::flush;
        return;
    }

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

        // 1b. Deterministic subtitle structural timeline analysis (gaps, dash speaker splits, SFX, utterance stitching)
        const QString richSrt = QStringLiteral(
            "1\n00:00:02,000 --> 00:00:03,400\nWait—\n\n"
            "2\n00:00:03,400 --> 00:00:05,200\nyou're wearing those flats?\n\n"
            "3\n00:00:05,500 --> 00:00:08,500\n- Excuse me?\n- Security, check the list.\n\n"
            "4\n00:00:11,500 --> 00:00:13,500\n[crowd murmuring]\n\n"
            "5\n00:00:13,700 --> 00:00:16,000\nWatch this! [gasps]\n");
        const auto richCues = SrtParser::parse(richSrt);
        const auto analysis = SrtParser::analyzeTimeline(richCues);
        requireCheck(std::abs(analysis.durationSec - 16.0) < 0.05,
                     "timeline analysis captures total duration");
        int silentCount = 0;
        int sfxOnlyCount = 0;
        int explicitTurnCount = 0;
        bool sawCleanGaspsStrip = false;
        for (const auto &ev : analysis.events)
        {
            if (ev.kind == SubtitleEventKind::SilentGap) ++silentCount;
            if (ev.kind == SubtitleEventKind::SfxOnly) ++sfxOnlyCount;
            if (ev.flags.contains(QStringLiteral("EXPLICIT_SPEAKER_CHANGE"))) ++explicitTurnCount;
            if (ev.spokenText == QStringLiteral("Watch this!") && ev.sfxTags.contains(QStringLiteral("[gasps]")))
            {
                sawCleanGaspsStrip = true;
            }
        }
        requireCheck(silentCount == 2,
                     "timeline analysis detects opening gap (0-2s) and mid-story gap (8.5-11.5s)");
        requireCheck(sfxOnlyCount == 1,
                     "timeline analysis isolates [crowd murmuring] as SFX_ONLY");
        requireCheck(explicitTurnCount == 2,
                     "timeline analysis splits multi-speaker '- ' cue into 2 explicit speaker turns");
        requireCheck(sawCleanGaspsStrip,
                     "timeline analysis strips inline [gasps] from spoken text and keeps SFX tag");
        bool stitchedOpening = false;
        for (const auto &u : analysis.utterances)
        {
            if (u.kind == SubtitleEventKind::Speech
                && u.text == QStringLiteral("Wait— you're wearing those flats?"))
            {
                stitchedOpening = true;
            }
        }
        requireCheck(stitchedOpening,
                     "timeline analysis stitches choppy mid-sentence cues into one utterance");
        const QString promptBlock = analysis.formatForPrompt();
        requireCheck(promptBlock.contains(QStringLiteral("TIMELINE EVENTS"))
                     && promptBlock.contains(QStringLiteral("STITCHED UTTERANCES")),
                     "timeline analysis formats structured prompt block");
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

    // 4b. Subtitle-Only 2-Stage Workflow (Architect -> Director), Post-Validator, Fallback & Re-analyze
    {
        const QString subOnlySrt = workDir.absoluteFilePath(QStringLiteral("microdrama_subtitles_only.srt"));
        {
            QFile f(subOnlySrt);
            requireCheck(f.open(QIODevice::WriteOnly), "write subtitle-only test srt");
            f.write("1\n00:00:02,000 --> 00:00:03,400\nWait—\n\n"
                    "2\n00:00:03,400 --> 00:00:05,200\nyou're wearing those flats?\n\n"
                    "3\n00:00:05,500 --> 00:00:08,500\n- Excuse me?\n- Security, check the list.\n\n"
                    "4\n00:00:11,500 --> 00:00:13,500\n[crowd murmuring]\n\n"
                    "5\n00:00:13,700 --> 00:00:16,000\nWatch this! [gasps]\n");
            f.close();
        }

        const QString stage1BlueprintJson = QStringLiteral(R"JSON({
          "language": "English",
          "formatType": "multi-speaker micro-drama",
          "socialNeedId": "significance",
          "narrativeMechanismId": "status_reversal",
          "suggestedPartCount": 2,
          "hookMechanic": "Immediate public scrutiny over a visible status marker challenges belonging within 15s.",
          "escalationPattern": "Authority threat escalates humiliation before an ally offers a concrete pivot.",
          "cliffhangerPattern": "Active entrance reveal shifts onlookers before the final confrontation.",
          "castRoles": [
            {"role": "Protagonist", "traits": "Underestimated guest"},
            {"role": "Antagonist", "traits": "Gatekeeper"}
          ],
          "overallSummary": "A gatekeeper challenges an invited guest, followed by a quiet reversal.",
          "emotionalArcSummary": "Curiosity -> Tension -> Surprise / Twist -> Triumph / Pride",
          "macroScenes": [
            {
              "sceneNumber": 1,
              "title": "Public Challenge",
              "startSec": 0.0,
              "endSec": 11.5,
              "settingArchetype": "Formal reception threshold",
              "emotionalGoal": "Tension",
              "emotionalGoalNote": "Immediate scrutiny escalates into an admission threat.",
              "sceneKind": "Hook",
              "includedEventIds": ["E01", "E02", "E03", "E04", "E05", "E06"]
            },
            {
              "sceneNumber": 2,
              "title": "The Reveal",
              "startSec": 11.5,
              "endSec": 16.0,
              "settingArchetype": "Brightly lit main floor",
              "emotionalGoal": "Triumph / Pride",
              "emotionalGoalNote": "Crowd shift validates the guest before the closing line.",
              "sceneKind": "Payoff / Resolution",
              "includedEventIds": ["E07", "E08"]
            }
          ]
        })JSON");

        const QString stage2DirectorJson = QStringLiteral(R"JSON({
          "language": "English",
          "overallSummary": "A gatekeeper challenges an invited guest, followed by a crowd-validated reversal.",
          "emotionalArcSummary": "Curiosity -> Tension -> Suspense / Anticipation -> Triumph / Pride",
          "scenes": [
            {
              "title": "Public Challenge",
              "phraseTranscript": "Wait— you're wearing those flats? Excuse me? Security, check the list.",
              "emotionalGoal": "Tension",
              "emotionalGoalNote": "Scrutiny escalates into a threat of exclusion.",
              "sceneKind": "Hook",
              "subscenes": [
                {
                  "startSec": 0.0,
                  "endSec": 2.0,
                  "transcript": "",
                  "emotionalGoal": "Curiosity",
                  "emotionalGoalNote": "Visual pause establishes the arrival before speech.",
                  "speechKind": "Silent / Music only",
                  "speaker": "None",
                  "speechTone": "Silent",
                  "sceneKind": "Hook",
                  "actionSummary": "Guest pauses at the formal entrance as a gatekeeper looks down.",
                  "viewKind": "Medium Wide (MWS)",
                  "cameraMotion": "Tracking / Follow",
                  "subjectsDescription": "Underestimated guest and poised gatekeeper",
                  "backgroundDescription": "Formal reception entryway"
                },
                {
                  "startSec": 2.0,
                  "endSec": 5.5,
                  "transcript": "Wait— you're wearing those flats?",
                  "emotionalGoal": "Humiliation / Shame",
                  "emotionalGoalNote": "Calls public attention to a plain wardrobe detail.",
                  "speechKind": "On-camera dialogue",
                  "speaker": "Antagonist",
                  "speechTone": "condescending",
                  "sceneKind": "Hook",
                  "actionSummary": "Gatekeeper delivers a pointed appraisal.",
                  "viewKind": "Medium Close-Up (MCU)",
                  "cameraMotion": "Push-in / Zoom in",
                  "subjectsDescription": "Poised gatekeeper raising one eyebrow",
                  "backgroundDescription": "Softly lit reception"
                },
                {
                  "startSec": 5.5,
                  "endSec": 6.4,
                  "transcript": "Excuse me?",
                  "emotionalGoal": "Tension",
                  "emotionalGoalNote": "Quick pushback signals the guest will not fold quietly.",
                  "speechKind": "On-camera dialogue",
                  "speaker": "Protagonist",
                  "speechTone": "startled",
                  "sceneKind": "Conflict / Confrontation",
                  "actionSummary": "Reverse angle catches the guest straightening up.",
                  "viewKind": "Over-the-Shoulder (OTS)",
                  "cameraMotion": "Static",
                  "subjectsDescription": "Guest holding steady eye contact",
                  "backgroundDescription": "Reception threshold"
                },
                {
                  "startSec": 6.4,
                  "endSec": 8.5,
                  "transcript": "Security, check the list.",
                  "emotionalGoal": "Tension",
                  "emotionalGoalNote": "Escalates the slight into an authority threat.",
                  "speechKind": "On-camera dialogue",
                  "speaker": "Antagonist",
                  "speechTone": "commanding",
                  "sceneKind": "Conflict / Confrontation",
                  "actionSummary": "Gatekeeper gestures toward check-in staff.",
                  "viewKind": "Over-the-Shoulder (OTS)",
                  "cameraMotion": "Static",
                  "subjectsDescription": "Gatekeeper signaling staff",
                  "backgroundDescription": "Staffed reception entrance"
                },
                {
                  "startSec": 8.5,
                  "endSec": 11.5,
                  "transcript": "",
                  "emotionalGoal": "Empathy / Vulnerability",
                  "emotionalGoalNote": "Held silence lets the sting land before the turnaround.",
                  "speechKind": "Silent / Music only",
                  "speaker": "None",
                  "speechTone": "Silent",
                  "sceneKind": "Reaction",
                  "actionSummary": "Guest steps aside to compose herself.",
                  "viewKind": "Close-Up (CU)",
                  "cameraMotion": "Static",
                  "subjectsDescription": "Guest steadying her breath",
                  "backgroundDescription": "Quieter alcove beside the reception"
                }
              ]
            },
            {
              "title": "The Reveal",
              "phraseTranscript": "Watch this!",
              "emotionalGoal": "Triumph / Pride",
              "emotionalGoalNote": "Crowd murmurs validate the reveal before the final line.",
              "sceneKind": "Payoff / Resolution",
              "subscenes": [
                {
                  "startSec": 11.5,
                  "endSec": 13.7,
                  "transcript": "",
                  "emotionalGoal": "Suspense / Anticipation",
                  "emotionalGoalNote": "Spreading crowd murmurs build curiosity.",
                  "speechKind": "Silent / Music only",
                  "speaker": "None",
                  "speechTone": "Silent",
                  "sceneKind": "Social Proof / Climax",
                  "actionSummary": "Attendees turn and murmur as the guest returns.",
                  "viewKind": "Medium Wide (MWS)",
                  "cameraMotion": "Pan / Tilt",
                  "subjectsDescription": "Clusters of guests turning toward the entrance",
                  "backgroundDescription": "Warmly lit reception hall"
                },
                {
                  "startSec": 13.7,
                  "endSec": 16.0,
                  "transcript": "Watch this!",
                  "emotionalGoal": "Triumph / Pride",
                  "emotionalGoalNote": "Confident delivery seals the reversal.",
                  "speechKind": "On-camera dialogue",
                  "speaker": "Protagonist",
                  "speechTone": "assured",
                  "sceneKind": "Payoff / Resolution",
                  "actionSummary": "Guest steps into the light as onlookers gasp.",
                  "viewKind": "Close-Up (CU)",
                  "cameraMotion": "Push-in / Zoom in",
                  "subjectsDescription": "Composed protagonist smiling calmly",
                  "backgroundDescription": "Bright pool of reception light"
                }
              ]
            }
          ]
        })JSON");

        const QString stateFile = workDir.absoluteFilePath(QStringLiteral("seq_cli_state.txt"));
        SequencedStoryTemplateCli seqCli(
            QStringLiteral("FakeTwoStageCli"),
            {stage1BlueprintJson, stage2DirectorJson, stage1BlueprintJson, stage2DirectorJson},
            stateFile);

        ExtractionOptions subOpts;
        subOpts.subtitleOnlyMode = true;
        subOpts.importedSrtPath = subOnlySrt;

        const auto subRes = awaitTask(extractor.extract(subOpts, &seqCli));
        requireCheck(subRes.ok && !subRes.usedFallbackWithoutCli,
                     "subtitle-only 2-stage extraction succeeded: " + subRes.errorMessage.toStdString());
        requireCheck(seqCli.invocationCount() == 2,
                     "subtitle-only workflow ran both Stage 1 Architect and Stage 2 Director (calls="
                         + std::to_string(seqCli.invocationCount()) + ")");
        requireCheck(subRes.storyTemplate.isSubtitleOnly()
                     && subRes.storyTemplate.inputMode == QStringLiteral("subtitles_only")
                     && subRes.storyTemplate.sourceVideoPath.isEmpty(),
                     "subtitle-only template marked subtitles_only with empty sourceVideoPath");
        requireCheck(subRes.storyTemplate.scenes.size() == 2
                     && subRes.storyTemplate.totalSubsceneCount() == 7,
                     "subtitle-only extraction produced 2 cohesive scenes and 7 timed beats");
        requireCheck(subRes.storyTemplate.scenes[0].subscenes[0].transcript.isEmpty()
                     && subRes.storyTemplate.scenes[0].subscenes[0].speechKind == QStringLiteral("Silent / Music only"),
                     "opening silent visual beat preserved with empty transcript");
        requireCheck(subRes.storyTemplate.scenes[1].subscenes[0].transcript.isEmpty()
                     && subRes.storyTemplate.scenes[1].subscenes[0].speechKind == QStringLiteral("Silent / Music only"),
                     "SFX-only crowd murmuring beat kept silent without leaking [crowd murmuring] into transcript");
        requireCheck(subRes.storyTemplate.socialNeedId == QStringLiteral("significance")
                     && subRes.storyTemplate.narrativeMechanismId == QStringLiteral("status_reversal")
                     && subRes.storyTemplate.suggestedPartCount == 2
                     && !subRes.storyTemplate.hookMechanic.isEmpty(),
                     "World3D Story DNA fields inherited cleanly from Stage 1 Architect");
        const auto w3dProps = subRes.storyTemplate.computeWorld3dProportions();
        requireCheck(w3dProps.dialoguePct + w3dProps.silentEmotionPct
                         + w3dProps.environmentDetailPct + w3dProps.otherActionPct == 100
                     && w3dProps.dialoguePct > 0 && (w3dProps.silentEmotionPct + w3dProps.environmentDetailPct + w3dProps.otherActionPct) > 0,
                     "Story DNA computes valid World3D clip-type proportions summing to 100%");
        const QString dnaBrief = subRes.storyTemplate.buildWorld3dStoryDnaBrief(2);
        requireCheck(dnaBrief.contains(QStringLiteral("~16 seconds"))
                     && dnaBrief.contains(QStringLiteral("2 part(s)"))
                     && dnaBrief.contains(QStringLiteral("significance"))
                     && dnaBrief.contains(QStringLiteral("status_reversal"))
                     && !dnaBrief.contains(QStringLiteral("wearing those flats")),
                     "World3D Story DNA brief encodes length/parts/arc/mechanics WITHOUT copying verbatim source dialogue");

        // ensureClipsAndKeyframes must short-circuit cleanly for subtitle-only templates
        requireCheck(!awaitTask(extractor.ensureClipsAndKeyframes(subRes.storyTemplate)),
                     "clip slicer skips subtitle-only templates without touching FFmpeg");

        // Verify post-validator detects defects (SFX leak, gap/overlap, dropped words, missed silent beat, merged speakers)
        {
            const auto analysis = SrtParser::analyzeTimeline(SrtParser::parseFile(subOnlySrt));
            VideoStoryTemplate broken;
            broken.inputMode = QStringLiteral("subtitles_only");
            broken.durationSec = 16.0;
            StoryTemplateScene sc;
            StoryTemplateSubscene sub;
            sub.startSec = 1.0; // gap at 0.0 -> 1.0
            sub.endSec = 14.0;  // swallowed 0-2s, 8.5-11.5s, 11.5-13.5s silent/SFX beats!
            sub.transcript = QStringLiteral("Wait [gasps]");
            sub.speaker = QStringLiteral("Protagonist / Antagonist");
            sc.subscenes.append(sub);
            broken.scenes.append(sc);

            const QStringList issues = VideoStoryExtractor::validateAndRepairSubtitleTemplate(broken, analysis);
            requireCheck(!issues.isEmpty(), "post-validator flags defective subtitle template");
            requireCheck(broken.scenes[0].subscenes[0].transcript == QStringLiteral("Wait"),
                         "post-validator strips leaked [gasps] from spoken transcript");
            requireCheck(std::abs(broken.scenes[0].subscenes[0].startSec - 0.0) < 0.01
                         && std::abs(broken.scenes[0].subscenes[0].endSec - 16.0) < 0.05,
                         "post-validator snaps broken timeline bounds to 0.0 -> durationSec");

            // Conditional repair trigger: Stage 1 blueprint -> defective Stage 2 -> automatic Stage 3 repair
            const QString defectiveStage2Json = QStringLiteral(R"JSON({
              "language": "English",
              "scenes": [
                {
                  "title": "Everything Squashed",
                  "emotionalGoal": "Tension",
                  "sceneKind": "Hook",
                  "subscenes": [
                    {
                      "startSec": 0.0,
                      "endSec": 16.0,
                      "transcript": "Wait [gasps]",
                      "speaker": "Protagonist / Antagonist",
                      "speechKind": "On-camera dialogue",
                      "emotionalGoal": "Tension",
                      "sceneKind": "Hook",
                      "viewKind": "Medium Shot (MS)",
                      "cameraMotion": "Static"
                    }
                  ]
                }
              ]
            })JSON");
            const QString repairState = workDir.absoluteFilePath(QStringLiteral("repair_cli_state.txt"));
            SequencedStoryTemplateCli repairCli(
                QStringLiteral("FakeRepairCli"),
                {stage1BlueprintJson, defectiveStage2Json, stage2DirectorJson},
                repairState);
            ExtractionOptions repairOpts;
            repairOpts.subtitleOnlyMode = true;
            repairOpts.importedSrtPath = subOnlySrt;
            const auto repRes = awaitTask(extractor.extract(repairOpts, &repairCli));
            requireCheck(repRes.ok && repairCli.invocationCount() == 3
                         && repRes.storyTemplate.scenes.size() == 2
                         && repRes.storyTemplate.totalSubsceneCount() == 7,
                         "post-validator automatically triggered surgical repair pass on defective Stage 2 output");
            requireCheck(store.deleteTemplate(repRes.storyTemplate.id), "deleted repaired subtitle template");
        }

        // Store persistence round-trip preserves subtitles_only mode & transcript.srt
        VideoStoryTemplate reloadedSub;
        requireCheck(store.loadTemplate(subRes.storyTemplate.id, &reloadedSub)
                     && reloadedSub.isSubtitleOnly()
                     && QFileInfo::exists(store.resolveAssetPath(reloadedSub.id, reloadedSub.srtRelPath)),
                     "subtitle-only template round-trips cleanly through store");

        // Re-analyze on subtitle-only template runs the 2-stage subtitle pipeline cleanly
        const auto reRes = awaitTask(extractor.reanalyzeAnnotations(reloadedSub, &seqCli));
        requireCheck(reRes.ok && reRes.storyTemplate.isSubtitleOnly() && seqCli.invocationCount() == 4,
                     "re-analyze on subtitle-only template ran 2-stage workflow");

        // Deterministic fallback without CLI (using pasted rawSubtitleContent + TikTok metadata hints)
        ExtractionOptions pasteOpts;
        pasteOpts.subtitleOnlyMode = true;
        pasteOpts.customTemplateName = QStringLiteral("Pasted Fallback Test");
        pasteOpts.sourceUrl = QStringLiteral("https://www.tiktok.com/shortdrama/episode/7706238379142173748/1");
        pasteOpts.sourceContextHint = QStringLiteral("Episode 1: 0.0s - 4.0s\nEpisode 2: 4.0s - 8.0s");
        pasteOpts.suggestedPartCountHint = 2;
        pasteOpts.rawSubtitleContent = QStringLiteral(
            "1\n00:00:01,500 --> 00:00:03,000\nNobody talks about this.\n\n"
            "2\n00:00:05,500 --> 00:00:08,000\nSix weeks later everything changed!\n");
        const auto fbRes = awaitTask(extractor.extract(pasteOpts, nullptr));
        requireCheck(fbRes.ok && fbRes.usedFallbackWithoutCli && fbRes.storyTemplate.isSubtitleOnly(),
                     "pasted raw subtitles fallback works cleanly without CLI");
        requireCheck(fbRes.storyTemplate.sourceUrl == pasteOpts.sourceUrl,
                     "sourceUrl preserved on extracted subtitle-only template");
        {
            VideoStoryTemplate reloadedFb;
            requireCheck(store.loadTemplate(fbRes.storyTemplate.id, &reloadedFb)
                         && reloadedFb.sourceUrl == pasteOpts.sourceUrl,
                         "sourceUrl round-trips through store JSON");
        }
        requireCheck(fbRes.storyTemplate.scenes.size() >= 2
                     && std::abs(fbRes.storyTemplate.scenes.first().startSec - 0.0) < 0.01
                     && std::abs(fbRes.storyTemplate.scenes.last().endSec - 8.0) < 0.05,
                     "fallback scenes cover 0.0 -> 8.0s contiguously");

        // Pane UI check for subtitle-only mode & mode switching
        {
            PaneVideoStoryTemplate subPane(&store, {&seqCli});
            requireCheck(subPane.loadTemplateById(reRes.storyTemplate.id),
                         "pane loaded subtitle-only template cleanly");
            auto *comboMode = subPane.findChild<QComboBox *>(QStringLiteral("comboStoryTemplateInputMode"));
            auto *btnOpenVid = subPane.findChild<QPushButton *>(QStringLiteral("buttonOpenTemplateVideo"));
            auto *btnImportTiktok = subPane.findChild<QPushButton *>(QStringLiteral("buttonImportTiktokStory"));
            auto *btnExtract = subPane.findChild<QPushButton *>(QStringLiteral("buttonExtractTemplate"));
            auto *btnCreateW3d = subPane.findChild<QPushButton *>(QStringLiteral("buttonCreateWorld3dFromTemplate"));
            auto *tree = subPane.findChild<QTreeWidget *>(QStringLiteral("treeVideoStoryScenes"));
            requireCheck(comboMode && subPane.inputMode() == QStringLiteral("subtitles_only"),
                         "pane auto-selected Subtitles Only mode for subtitle-only template");
            requireCheck(btnOpenVid && btnOpenVid->isHidden(),
                         "Open Video button hidden in Subtitles Only mode");
            requireCheck(btnImportTiktok && btnImportTiktok->isEnabled(),
                         "Import TikTok button present and enabled in PaneVideoStoryTemplate");
            requireCheck(btnExtract && btnExtract->isEnabled(),
                         "Extract button enabled in Subtitles Only mode without video");
            requireCheck(btnCreateW3d && btnCreateW3d->isEnabled(),
                         "Create 3D Story button enabled for saved template with scenes");
            QString emittedTemplateId;
            QObject::connect(&subPane, &PaneVideoStoryTemplate::createWorld3dFromTemplateRequested,
                             &subPane, [&](const QString &id) { emittedTemplateId = id; });
            btnCreateW3d->click();
            QCoreApplication::processEvents();
            requireCheck(emittedTemplateId == reRes.storyTemplate.id,
                         "Create 3D Story button emits createWorld3dFromTemplateRequested with template ID");
            requireCheck(tree && tree->isColumnHidden(2) && tree->topLevelItemCount() == 2,
                         "Clip column hidden and 2 deduced scenes shown in subtitle-only mode");

            subPane.setInputMode(QStringLiteral("video"));
            QCoreApplication::processEvents();
            requireCheck(!btnOpenVid->isHidden(), "Open Video button visible again when switching back to Video mode");

            const QSize subPaneMin = subPane.minimumSizeHint();
            requireCheck(subPaneMin.width() <= 1050 && subPaneMin.height() <= 700,
                         "PaneVideoStoryTemplate keeps compact minimumSizeHint with mode/paste controls ("
                             + std::to_string(subPaneMin.width()) + "x" + std::to_string(subPaneMin.height()) + ")");
        }

        requireCheck(store.deleteTemplate(subRes.storyTemplate.id), "deleted subtitle-only template");
        requireCheck(store.deleteTemplate(fbRes.storyTemplate.id), "deleted pasted fallback template");
    }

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

    // 5. Cold-Open Flash-Forward & Loop detection check (YouTube / in-medias-res preview DNA)
    {
        QList<SrtCue> ffCues;
        auto addCue = [&](double s, double e, const QString &t) {
            SrtCue c;
            c.index = ffCues.size() + 1;
            c.startSec = s;
            c.endSec = e;
            c.text = t;
            ffCues.append(c);
        };
        // Cold-open preview (0..18s) lifted from intense climax at 95..113s
        addCue(0.5, 5.5, QStringLiteral("Mr. Richard you actually know this broke mechanic?"));
        addCue(6.0, 12.0, QStringLiteral("No way Mr. Richard knows some broke mechanic in coveralls."));
        addCue(12.5, 18.0, QStringLiteral("Your acting is insane you could be in Hollywood right now."));
        // True chronological beginning (20.0s)
        addCue(20.0, 26.0, QStringLiteral("I am the founder and chairman of Maple Airlines flying north."));
        addCue(28.0, 36.0, QStringLiteral("I spent three hours fixing the engine on the tarmac before boarding."));
        addCue(40.0, 48.0, QStringLiteral("Sir you have the wrong cabin first class is not for mechanics."));
        addCue(52.0, 62.0, QStringLiteral("Security come to first class we have a passenger who refuses to move."));
        addCue(68.0, 78.0, QStringLiteral("Take this hundred dollars and walk to economy right now buddy."));
        addCue(82.0, 90.0, QStringLiteral("Mr. Richard thank goodness you arrived please handle this intruder."));
        // Intense scene replay in full context (95..113s)
        addCue(95.0, 100.0, QStringLiteral("Mr. Richard you actually know this broke mechanic?"));
        addCue(101.0, 106.5, QStringLiteral("No way Mr. Richard knows some broke mechanic in coveralls."));
        addCue(107.0, 113.0, QStringLiteral("Your acting is insane you could be in Hollywood right now."));
        addCue(116.0, 124.0, QStringLiteral("Chairman I am stepping off the plane right now please go ahead."));

        const auto ffAnalysis = SrtParser::analyzeTimeline(ffCues);
        requireCheck(ffAnalysis.coldOpen.detected, "detected cold-open flash-forward preview in SRT");
        requireCheck(std::abs(ffAnalysis.coldOpen.trueBeginSec - 20.0) < 0.5,
                     "pinpointed exact true chronological beginning at 20.0s");
        requireCheck(ffAnalysis.coldOpen.previewEndSec <= ffAnalysis.coldOpen.trueBeginSec + 0.01,
                     "preview end does not exceed trueBeginSec");
        requireCheck(ffAnalysis.coldOpen.replayStartSec >= 94.0 && ffAnalysis.coldOpen.replayEndSec <= 115.0,
                     "pinpointed later intense replay scene window 95..113s");
        requireCheck(ffAnalysis.formatForPrompt().contains(QStringLiteral("COLD-OPEN FLASH-FORWARD PREVIEW DETECTED")),
                     "prompt block highlights detected cold-open preview and true beginning");

        VideoStoryTemplate coldTpl;
        coldTpl.id = QStringLiteral("cold-open-dna-test");
        coldTpl.name = QStringLiteral("Cold Open DNA Test");
        coldTpl.inputMode = QStringLiteral("subtitles_only");
        coldTpl.durationSec = 124.0;
        coldTpl.hasColdOpenPreview = true;
        coldTpl.trueBeginSec = 20.0;
        coldTpl.coldOpenReplayStartSec = 95.0;
        coldTpl.coldOpenReplayEndSec = 113.0;
        coldTpl.coldOpenPreviewPattern = QStringLiteral("Lift a false-hope authority confrontation without spoiling the hidden reveal.");
        coldTpl.intensePreviewCandidates = {QStringLiteral("False-hope confrontation"), QStringLiteral("Final authority reveal")};
        const auto rtCold = VideoStoryTemplate::fromJson(coldTpl.toJson());
        requireCheck(rtCold.hasColdOpenPreview
                     && std::abs(rtCold.trueBeginSec - 20.0) < 0.01
                     && rtCold.intensePreviewCandidates.size() == 2
                     && rtCold.buildWorld3dStoryDnaBrief(1).contains(QStringLiteral("Flash-forward cold-open preview: YES")),
                     "cold-open preview DNA round-trips cleanly and appears in World3D DNA brief");
    }

    std::cout << "Video story template checks passed: SRT parser, model edits, FFmpeg cut/clip slicing, CLI extraction & UI.\n";
}
