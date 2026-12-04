#ifndef AUTOPILOTCOMMAND_H
#define AUTOPILOTCOMMAND_H

#include <QJsonObject>
#include <QStringList>

// Headless daily CLI harness (`QuantumSocial autopilot <action> --workspace <dir>`).
// Runs stats sync, hygiene audit, 1:1 strategy evolution, jittered/cooldown-safe
// queue planning, and due-post publishing with a workspace QLockFile and optional
// rate-limited Telegram alerts (max 2/day on fatal login/CAPTCHA blocks).
class AutopilotCommand
{
public:
    static int run(const QStringList &arguments);
    static QJsonObject runAction(const QStringList &arguments, int *outExitCode = nullptr);
};

#endif // AUTOPILOTCOMMAND_H
