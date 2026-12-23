#pragma GCC optimize("O1")

#include "AbstractCli.h"
#include "gui/WidgetWorld3dStudio.h"
#include "gui/panes/PanePublishing.h"
#include "model/FavoriteHooks.h"
#include "model/PreferredHashtags.h"
#include "model/TableAccounts.h"
#include "model/TableProjects.h"
#include "model/research/ResearchStore.h"
#include "model/videogen/AbstractGenerationMethod.h"
#include "model/videogen/AbstractVideoGenerator.h"
#include "model/videogen/TableGenerationSettings.h"
#include "model/videogen/UpgradeOverlayComposer.h"
#include "model/videogen/VideoClipProcessing.h"
#include "model/videos/TableVideos.h"
#include "model/world3d/Abstract3dRenderer.h"
#include "model/world3d/World3dLearningJournal.h"
#include "model/world3d/World3dProductionWorkflow.h"
#include "model/world3d/World3dSchemas.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QCoro/QCoroTimer>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPlainTextEdit>
#include <QProcess>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTemporaryDir>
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
T awaitW3d(QCoro::Task<T> task)
{
    bool done = false;
    T result{};
    auto run = [&]() -> QCoro::Task<void> {
        result = co_await task;
        done = true;
    };
    auto handle = run();
    QElapsedTimer timer;
    timer.start();
    while (!done && timer.elapsed() < 90000)
    {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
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

} // namespace

void checkWorld3dWorkflow(const QDir &root)
{
    const QDir workDir(root.absoluteFilePath(QStringLiteral("world3d_checks")));
    workDir.mkpath(QStringLiteral("."));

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
        cfg.dialoguePct = 60; // sum = 105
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
            "elif 'ALTERNATE OPENING VERSION' in prompt:\n"
            "    print(json.dumps({\n"
            "        'label': 'Begin Alt (Cold Confrontation)',\n"
            "        'hookAngle': 'Starts directly on sharp accusation with low push-in',\n"
            "        'scenes': [\n"
            "            {'clipType': 'dialogue', 'targetDurationSec': 4.0, 'locationId': 'gala', 'characterIds': ['claire', 'victor'], 'hasPeople': True,\n"
            "             'speakerId': 'claire', 'listenerId': 'victor', 'dialogueText': 'Check the date on the original patent, Victor.',\n"
            "             'mood': 'tension', 'cameraShot': 'tight push-in close-up', 'actionSummary': 'Claire places the leather folder on the marble table',\n"
            "             'visualDescription': 'Alternate opening confrontation in Gala Hall'},\n"
            "            {'clipType': 'dialogue', 'targetDurationSec': 4.0, 'locationId': 'gala', 'characterIds': ['victor', 'claire'], 'hasPeople': True,\n"
            "             'speakerId': 'victor', 'listenerId': 'claire', 'dialogueText': 'You brought a fake into my hall?',\n"
            "             'mood': 'tension', 'cameraShot': 'low Dutch angle medium', 'actionSummary': 'Victor leans slightly forward with narrowed eyes',\n"
            "             'visualDescription': 'Victor reacts sharply in Gala Hall'},\n"
            "            {'clipType': 'silent_emotion', 'targetDurationSec': 3.5, 'locationId': 'gala', 'characterIds': ['claire'], 'hasPeople': True,\n"
            "             'speakerId': '', 'listenerId': '', 'dialogueText': '',\n"
            "             'mood': 'resolve', 'cameraShot': 'slow orbital close-up', 'actionSummary': 'Claire smiles subtly and turns toward the spotlight',\n"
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
    const QList<AbstractCli *> clis{&cliClaude, &cliNeon, &cliAstra};

    {
        QSettings settings;
        settings.remove(QStringLiteral("World3dStudio"));
        TableGenerationSettings gSettings(workDir.absolutePath());
        ResearchStore store(workDir.absolutePath());
        WidgetWorld3dStudio studio(clis, &gSettings, &store, workDir.absolutePath());

        auto *comboScript = studio.findChild<QComboBox *>(QStringLiteral("comboWorld3dScriptCli"));
        auto *comboScene = studio.findChild<QComboBox *>(QStringLiteral("comboWorld3dSceneCli"));
        auto *comboNeed = studio.findChild<QComboBox *>(QStringLiteral("comboWorld3dSocialNeed"));
        auto *comboMech = studio.findChild<QComboBox *>(QStringLiteral("comboWorld3dMechanism"));
        auto *editIdea = studio.findChild<QPlainTextEdit *>(QStringLiteral("plainTextWorld3dIdea"));
        auto *spinMin = studio.findChild<QDoubleSpinBox *>(QStringLiteral("spinWorld3dTargetMinutes"));
        auto *spinImg = studio.findChild<QSpinBox *>(QStringLiteral("spinWorld3dImageRetries"));
        auto *spinVid = studio.findChild<QSpinBox *>(QStringLiteral("spinWorld3dVideoRetries"));
        auto *spinTwk = studio.findChild<QSpinBox *>(QStringLiteral("spinWorld3dTotalTweaks"));
        auto *spinParts = studio.findChild<QSpinBox *>(QStringLiteral("spinWorld3dTotalParts"));
        auto *spinBegins = studio.findChild<QSpinBox *>(QStringLiteral("spinWorld3dNumberOfBegins"));
        auto *spinMinBegin = studio.findChild<QSpinBox *>(QStringLiteral("spinWorld3dMinSecBegin"));

        requireW3d(comboScript && comboScript->currentText() == cliAstra.getName(),
                   "Script CLI defaults to Astra High");
        requireW3d(comboScene && comboScene->currentText() == cliNeon.getName(),
                   "Scene Breakdown CLI defaults to Gemini Neon XHigh");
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
        QWheelEvent wheelDown(QPointF(5, 5), QPointF(5, 5), QPoint(0, 0), QPoint(0, -120),
                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(comboStyle, &wheelDown);
        requireW3d(comboStyle->currentData().toString() == QStringLiteral("realistic"),
                   "Wheel event on unfocused Style combo must not silently switch Realistic to Manga");
    }

    // 6. Full 9-Step Workflow end-to-end (mock 3D renderer + alternating Gemini/Flow + voice lock + TRIM_END + Tier 1 escalation + Learning Journal)
    qputenv("QS_WORLD3D_ALLOW_SYNTH_VOICE_FALLBACK", "1");
    Mock3dRenderer mockRenderer;
    World3d::Abstract3dRenderer::ScopedOverride rendererGuard(&mockRenderer);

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
    st.config.videoGeneratorIds = {genGemini.getId(), genFlow.getId()};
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

    const auto fullRes = awaitW3d(wf.runFullPipeline(ctx));
    requireW3d(fullRes.ok, std::string("Full 9-step workflow failed: ") + fullRes.message.toStdString());
    requireW3d(QFileInfo::exists(fullRes.outputPath), "assembled final MP4 exists");
    requireW3d(wf.state().scriptReviewHistory.size() == 2 && wf.state().scriptReviewHistory.last().done,
               "Step 2 script review looped until done=true");
    requireW3d(wf.state().characters.size() == 2
               && wf.state().characters[0].voiceId != wf.state().characters[1].voiceId,
               "Step 3 locked unique Kokoro voices per character");

    // Verify Step 5 inserted the pradize.com fashion upgrade scene
    bool foundUpgrade = false;
    for (const auto &sc : wf.state().scenes)
    {
        if (sc.isFashionUpgrade)
        {
            foundUpgrade = true;
            requireW3d(!sc.hasPeople && sc.voiced3dClipPath == sc.finalClipPath,
                       "non-people upgrade scene stays crisp 3D + pradize.com overlay without burning video gen");
        }
    }
    requireW3d(foundUpgrade, "Step 5 inserted fashion upgrade scene");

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
    }

    // 8c. Verify Chunked Step 3a+3b (long multi-block script) AND real built-in software 3D renderer (manga style)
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

    // Test built-in Python 3D perspective software renderer directly (no mock override)
    {
        World3d::Abstract3dRenderer::ScopedOverride clearOverride(nullptr);
        const auto *realRenderer = World3d::Abstract3dRenderer::activeRenderer();
        requireW3d(realRenderer->isAvailable(), "Real 3D renderer (Blender or built-in software fallback) is available");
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

    // 9. Verify Method 4 is excluded from auto-generation, while saved creatives join PanePublishing auto-publish pool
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
        const auto eligible = pub.collectEligibleCreatives(10, true);
        bool foundWorld3d = false;
        for (const auto &ec : eligible)
        {
            if (ec.shortCode == code)
            {
                foundWorld3d = true;
                break;
            }
        }
        requireW3d(foundWorld3d, "human-generated world_3d creative automatically joins PanePublishing eligible pool");
    }

    qunsetenv("QS_WORLD3D_ALLOW_SYNTH_VOICE_FALLBACK");
    std::cout << "World3d checks passed: PDF psychology, voice lock, 9-step workflow, alternation, QA TRIM_END, escalation journal, 3D-only, scene insert & publishing.\n";
}
