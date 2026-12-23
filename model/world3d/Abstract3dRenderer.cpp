#pragma GCC optimize("O1")

#include "Abstract3dRenderer.h"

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
    static const Blender3dRenderer kDefaultBlender;
    return &kDefaultBlender;
}

QString Blender3dRenderer::name() const
{
    return QStringLiteral("Blender 3D (headless)");
}

QString Blender3dRenderer::installCommand() const
{
    return QStringLiteral("sudo apt-get update && sudo apt-get install -y blender xvfb");
}

QString Blender3dRenderer::scriptPath()
{
#ifdef WORLD3D_SCRIPT_DIR
    const QString compiled = QDir(QString::fromUtf8(WORLD3D_SCRIPT_DIR))
                                 .absoluteFilePath(QStringLiteral("render_world_3d.py"));
    if (QFileInfo::exists(compiled))
    {
        return compiled;
    }
#endif
    const QString appRel = QDir(QCoreApplication::applicationDirPath())
                               .absoluteFilePath(QStringLiteral("../model/world3d/render_world_3d.py"));
    if (QFileInfo::exists(appRel))
    {
        return appRel;
    }
    return QDir::current().absoluteFilePath(QStringLiteral("model/world3d/render_world_3d.py"));
}

namespace
{
QString softwareScriptPath()
{
#ifdef WORLD3D_SCRIPT_DIR
    const QString compiled = QDir(QString::fromUtf8(WORLD3D_SCRIPT_DIR))
                                 .absoluteFilePath(QStringLiteral("render_world_3d_software.py"));
    if (QFileInfo::exists(compiled))
    {
        return compiled;
    }
#endif
    const QString appRel = QDir(QCoreApplication::applicationDirPath())
                               .absoluteFilePath(QStringLiteral("../model/world3d/render_world_3d_software.py"));
    if (QFileInfo::exists(appRel))
    {
        return appRel;
    }
    return QDir::current().absoluteFilePath(QStringLiteral("model/world3d/render_world_3d_software.py"));
}
} // namespace

bool Blender3dRenderer::isAvailable(QString *outReason) const
{
    const QString blenderExe = QStandardPaths::findExecutable(QStringLiteral("blender"));
    if (!blenderExe.isEmpty() && QFileInfo::exists(scriptPath()))
    {
        return true;
    }
    // Automatic built-in Python 3D perspective software fallback when Blender isn't installed yet
    const QString pyExe = QStandardPaths::findExecutable(QStringLiteral("python3"));
    const QString ffmpegExe = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (!pyExe.isEmpty() && !ffmpegExe.isEmpty() && QFileInfo::exists(softwareScriptPath()))
    {
        if (outReason)
        {
            *outReason = QObject::tr("Using built-in 3D software renderer (install Blender for Eevee/Freestyle: %1)")
                             .arg(installCommand());
        }
        return true;
    }
    if (outReason)
    {
        *outReason = QObject::tr("Blender is not installed and software 3D fallback is unavailable. Run: %1")
                         .arg(installCommand());
    }
    return false;
}

QCoro::Task<Abstract3dRenderer::RenderResult> Blender3dRenderer::renderScene(RenderRequest request) const
{
    RenderResult res;
    QString availReason;
    if (!isAvailable(&availReason))
    {
        res.error = availReason;
        co_return res;
    }

    QDir outDir(request.outputDir);
    outDir.mkpath(QStringLiteral("."));

    // Ensure a per-scene input payload exists so render_world_3d.py always has complete data
    QString payloadPath = request.sceneSpecJsonPath;
    if (payloadPath.isEmpty() || !QFileInfo::exists(payloadPath))
    {
        QJsonArray charsArr;
        for (const auto &ch : request.characters)
        {
            charsArr.append(ch.toJson());
        }
        const QJsonObject payload{
            {QStringLiteral("styleId"), request.styleId},
            {QStringLiteral("width"), request.width},
            {QStringLiteral("height"), request.height},
            {QStringLiteral("fps"), request.fps},
            {QStringLiteral("durationSec"), request.durationSec},
            {QStringLiteral("scene"), request.scene.toJson()},
            {QStringLiteral("location"), request.location.toJson()},
            {QStringLiteral("characters"), charsArr}
        };
        payloadPath = outDir.absoluteFilePath(
            QStringLiteral("%1_render_input.json").arg(request.sceneId));
        QSaveFile f(payloadPath);
        if (!f.open(QIODevice::WriteOnly))
        {
            res.error = QObject::tr("Failed to write 3D render payload: %1").arg(f.errorString());
            co_return res;
        }
        f.write(QJsonDocument(payload).toJson(QJsonDocument::Indented));
        if (!f.commit())
        {
            res.error = QObject::tr("Failed to commit 3D render payload: %1").arg(f.errorString());
            co_return res;
        }
    }

    const QString blenderExe = QStandardPaths::findExecutable(QStringLiteral("blender"));
    const QString xvfbExe = QStandardPaths::findExecutable(QStringLiteral("xvfb-run"));
    const QString script = scriptPath();
    const bool useBlender = !blenderExe.isEmpty() && QFileInfo::exists(script);

    QString program;
    QStringList args;
    if (useBlender)
    {
        program = blenderExe;
        if (!xvfbExe.isEmpty())
        {
            program = xvfbExe;
            args << QStringLiteral("-a")
                 << QStringLiteral("-s") << QStringLiteral("-screen 0 1280x720x24")
                 << blenderExe;
        }
        args << QStringLiteral("--background")
             << QStringLiteral("--factory-startup")
             << QStringLiteral("--python") << script
             << QStringLiteral("--");
    }
    else
    {
        program = QStandardPaths::findExecutable(QStringLiteral("python3"));
        args << softwareScriptPath();
    }
    args << payloadPath
         << request.sceneId
         << outDir.absolutePath()
         << request.styleId
         << QString::number(request.durationSec, 'f', 2)
         << QString::number(request.width)
         << QString::number(request.height)
         << QString::number(request.fps);

    QProcess proc;
    proc.setWorkingDirectory(outDir.absolutePath());
    proc.start(program, args);
    if (!proc.waitForStarted(10000))
    {
        res.error = QObject::tr("Failed to launch Blender 3D renderer: %1").arg(proc.errorString());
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
        res.error = QObject::tr("Blender 3D render timed out for scene %1.").arg(request.sceneId);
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
        res.error = QObject::tr("Blender exited (%1) without WORLD3D_JSON result. Stderr: %2")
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

    if (res.videoPath.isEmpty() || !QFileInfo::exists(res.videoPath))
    {
        res.error = QObject::tr("Blender finished without producing scene MP4 for %1.").arg(request.sceneId);
    }
    co_return res;
}

} // namespace World3d
