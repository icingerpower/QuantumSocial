#pragma GCC optimize("O1")

#include "Abstract3dRenderer.h"
#include "World3dStage.h"

#include <QCoreApplication>
#include <QCoro/QCoroTimer>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>

#include <chrono>

namespace World3d
{

namespace
{
const Abstract3dRenderer *g_rendererOverride = nullptr;
}

Abstract3dRenderer::ScopedOverride::ScopedOverride(const Abstract3dRenderer *renderer)
    : m_previous(g_rendererOverride)
{
    g_rendererOverride = renderer;
}

Abstract3dRenderer::ScopedOverride::~ScopedOverride()
{
    g_rendererOverride = m_previous;
}

const Abstract3dRenderer *Abstract3dRenderer::activeRenderer()
{
    if (g_rendererOverride)
    {
        return g_rendererOverride;
    }
    static const StageRenderer kStage;
    return &kStage;
}

QString StageRenderer::name() const
{
    return QStringLiteral("World3D / WebGL");
}

QString StageRenderer::installCommand() const
{
    return QStringLiteral("python3 -m pip install playwright pillow numpy && python3 -m playwright install chromium");
}

QString StageRenderer::scriptPath()
{
    const QString script = QStringLiteral("render_stage.py");
#ifdef WORLD3D_SCRIPT_DIR
    const auto compiled = QDir(QString::fromUtf8(WORLD3D_SCRIPT_DIR)).absoluteFilePath(script);
    if (QFileInfo::exists(compiled)) return compiled;
#endif
    const auto relative = QStringLiteral("model/world3d/") + script;
    const auto installed = QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("../" + relative);
    return QFileInfo::exists(installed) ? installed : QDir::current().absoluteFilePath(relative);
}

bool StageRenderer::isAvailable(QString *outReason) const
{
    const auto directory = QFileInfo(scriptPath()).dir();
    if (directory.exists(QStringLiteral("stage.js")) && directory.exists(QStringLiteral("stage_props.js"))
        && !QStandardPaths::findExecutable(QStringLiteral("python3")).isEmpty()
        && !QStandardPaths::findExecutable(QStringLiteral("ffmpeg")).isEmpty()
        && QFileInfo::exists(scriptPath()))
    {
        return true;
    }
    if (outReason)
    {
        *outReason = QObject::tr("Install FFmpeg and the World3D Python dependencies. %1").arg(installCommand());
    }
    return false;
}

QCoro::Task<Abstract3dRenderer::RenderResult> StageRenderer::renderScene(RenderRequest request) const
{
    RenderResult res;
    QString availReason;
    if (!isAvailable(&availReason))
    {
        res.error = availReason;
        co_return res;
    }

    request.styleId = request.styleId.trimmed().toLower();
    request.scene.sceneId = request.sceneId;
    if (request.sceneId.isEmpty() || QFileInfo(request.sceneId).fileName() != request.sceneId)
    {
        res.error = QObject::tr("Invalid 3D scene identifier.");
        co_return res;
    }
    if (request.staging.isEmpty())
    {
        World3dProductionState local;
        local.locations.append(request.location);
        local.characters = request.characters;
        if (request.scene.characterIds.isEmpty())
            for (const auto &actor : request.characters) request.scene.characterIds << actor.id;
        local.scenes.append(request.scene);
        prepareStage(local);
        request.staging = stageShot(local, request.scene);
    }
    QDir outDir(request.outputDir);
    outDir.mkpath(QStringLiteral("."));

    // Ensure a per-scene input payload exists so render_stage.py always has complete data
    QString payloadPath = request.sceneSpecJsonPath;
    if (payloadPath.isEmpty() || !QFileInfo::exists(payloadPath))
    {
        QJsonArray charsArr;
        for (const auto &ch : request.characters)
        {
            charsArr.append(ch.toJson());
        }
        QJsonObject payload{
            {QStringLiteral("styleId"), request.styleId},
            {QStringLiteral("width"), request.width},
            {QStringLiteral("height"), request.height},
            {QStringLiteral("fps"), request.fps},
            {QStringLiteral("durationSec"), request.durationSec},
            {QStringLiteral("scene"), request.scene.toJson()},
            {QStringLiteral("location"), request.location.toJson()},
            {QStringLiteral("characters"), charsArr}
        };
        for (auto it = request.staging.begin(); it != request.staging.end(); ++it)
        {
            payload.insert(it.key(), it.value());
        }
        payloadPath = outDir.absoluteFilePath(
            QStringLiteral("%1_render_input.json").arg(request.sceneId));
        QSaveFile f(payloadPath);
        if (!f.open(QIODevice::WriteOnly))
        {
            res.error = QObject::tr("Failed to write 3D render payload: %1").arg(f.errorString());
            co_return res;
        }
        const QByteArray json = QJsonDocument(payload).toJson(QJsonDocument::Indented);
        if (f.write(json) != json.size() || !f.commit())
        {
            res.error = QObject::tr("Failed to commit 3D render payload: %1").arg(f.errorString());
            co_return res;
        }
    }

    const QString program = QStandardPaths::findExecutable(QStringLiteral("python3"));
    const QStringList args{scriptPath(), payloadPath, outDir.absolutePath()};
    QProcess proc;
    proc.setWorkingDirectory(outDir.absolutePath());
    proc.start(program, args);
    if (!proc.waitForStarted(10000))
    {
        res.error = QObject::tr("Failed to launch 3D renderer: %1").arg(proc.errorString());
        co_return res;
    }

    QElapsedTimer timer;
    timer.start();
    constexpr qint64 kTimeoutMs = 300000; // 5 minutes max per scene
    while (proc.state() != QProcess::NotRunning && timer.elapsed() < kTimeoutMs)
    {
        co_await QCoro::sleepFor(std::chrono::milliseconds(150));
    }
    if (proc.state() != QProcess::NotRunning)
    {
        proc.kill();
        proc.waitForFinished(3000);
        res.error = QObject::tr("3D render timed out for scene %1.").arg(request.sceneId);
        co_return res;
    }

    const QByteArray stdOut = proc.readAllStandardOutput();
    const QByteArray stdErr = proc.readAllStandardError();

    QJsonObject parsed;
    const QList<QByteArray> lines = stdOut.split('\n');
    for (int i = lines.size() - 1; i >= 0; --i)
    {
        const QByteArray line = lines[i].trimmed();
        if (line.startsWith("WORLD3D_JSON:"))
        {
            const QByteArray jsonPart = line.mid(13);
            const QJsonDocument doc = QJsonDocument::fromJson(jsonPart);
            if (doc.isObject())
            {
                parsed = doc.object();
                break;
            }
        }
    }

    if (parsed.isEmpty())
    {
        res.error = QObject::tr("3D renderer exited (%1) without WORLD3D_JSON result. Stderr: %2")
                        .arg(proc.exitCode())
                        .arg(QString::fromUtf8(stdErr.right(800)));
        co_return res;
    }

    const QString scriptErr = parsed.value(QStringLiteral("error")).toString().trimmed();
    if (!scriptErr.isEmpty())
    {
        res.error = scriptErr;
        co_return res;
    }

    res.videoPath = parsed.value(QStringLiteral("video")).toString();
    res.startFramePath = parsed.value(QStringLiteral("startFrame")).toString();
    res.endFramePath = parsed.value(QStringLiteral("endFrame")).toString();
    res.durationSec = parsed.value(QStringLiteral("durationSec")).toDouble(request.durationSec);

    const bool referenceOnly = request.staging.value("referenceOnly").toBool();
    if (!QFileInfo::exists(res.startFramePath)
        || (!referenceOnly && (!QFileInfo::exists(res.videoPath) || !QFileInfo::exists(res.endFramePath))))
    {
        res.error = QObject::tr("3D renderer did not produce all frames and video for %1.").arg(request.sceneId);
    }
    co_return res;
}

} // namespace World3d
