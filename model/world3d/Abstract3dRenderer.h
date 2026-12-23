#ifndef ABSTRACT3DRENDERER_H
#define ABSTRACT3DRENDERER_H

#include "World3dSchemas.h"

#include <QCoro/QCoroTask>
#include <QJsonObject>
#include <QString>

namespace World3d
{

// Abstract 3D scene renderer for Step 6 of the 3D World generation workflow.
// Default implementation drives headless Blender 4.x via xvfb-run +
// model/world3d/render_world_3d.py. Tests can install a scoped override
// without launching Blender.
class Abstract3dRenderer
{
public:
    struct RenderRequest
    {
        QString sceneSpecJsonPath;
        QString sceneId;
        QString styleId = QStringLiteral("realistic");
        double durationSec = 4.0;
        int width = 720;
        int height = 1280;
        int fps = 24;
        QString outputDir;
        World3dScene scene;
        World3dLocation location;
        QList<World3dCharacter> characters;
    };

    struct RenderResult
    {
        QString videoPath;
        QString startFramePath;
        QString endFramePath;
        double durationSec = 0.0;
        QString error;
    };

    virtual ~Abstract3dRenderer() = default;

    virtual QString name() const = 0;
    virtual bool isAvailable(QString *outReason = nullptr) const = 0;
    virtual QString installCommand() const = 0;
    virtual QCoro::Task<RenderResult> renderScene(RenderRequest request) const = 0;

    // Active renderer used by World3dProductionWorkflow (defaults to Blender3dRenderer).
    static const Abstract3dRenderer *activeRenderer();

    // RAII override for unit tests or alternative engines.
    class ScopedOverride
    {
    public:
        explicit ScopedOverride(const Abstract3dRenderer *renderer);
        ~ScopedOverride();

    private:
        const Abstract3dRenderer *m_previous = nullptr;
    };
};

class Blender3dRenderer final : public Abstract3dRenderer
{
public:
    QString name() const override;
    bool isAvailable(QString *outReason = nullptr) const override;
    QString installCommand() const override;
    QCoro::Task<RenderResult> renderScene(RenderRequest request) const override;

    static QString scriptPath();
};

} // namespace World3d

#endif // ABSTRACT3DRENDERER_H
