#ifndef WORLD3DCOMMAND_H
#define WORLD3DCOMMAND_H

#include <QStringList>

// Headless CLI entry point:
//   QuantumSocial world3d <projectDir> <workingDir> [partNumber]
// Runs/resumes the full 9-step World3dProductionWorkflow for an existing project
// using the exact saved config, CLIs, Kokoro voices, 3D renderer, and video backends.
class World3dCommand
{
public:
    static int run(const QStringList &arguments);
};

#endif // WORLD3DCOMMAND_H
