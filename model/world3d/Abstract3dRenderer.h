#ifndef ABSTRACT3DRENDERER_H
#define ABSTRACT3DRENDERER_H

#include "World3dSchemas.h"

#include <QCoro/QCoroTask>
#include <QJsonObject>
#include <QString>

namespace World3d
{

// Step 6 scene renderer. Tests can install a scoped override.
class Abstract3dRenderer
{
public:
    struct RenderRequest
    {
        QString sceneSpecJsonPath;
        QJsonObject staging;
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

    // Active renderer used by World3dProductionWorkflow (defaults to StageRenderer).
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

class StageRenderer final : public Abstract3dRenderer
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
