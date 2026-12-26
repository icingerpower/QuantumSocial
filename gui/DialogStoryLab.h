#pragma once

#include <QDialog>
#include <QJsonObject>

class QProcess;

namespace World3d
{
struct World3dConfig;
}

class DialogStoryLab : public QDialog
{
public:
    DialogStoryLab(const World3d::World3dConfig &config, const QString &projectDir,
                   bool canAdopt, QWidget *parent = nullptr);
    QJsonObject selection() const { return m_selection; }
    void reject() override;

private:
    QProcess *m_worker;
    QJsonObject m_selection;
};
