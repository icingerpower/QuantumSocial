#ifndef DIALOGGENERATEAGAIN_H
#define DIALOGGENERATEAGAIN_H

#include <QDialog>
#include <QString>

namespace Ui { class DialogGenerateAgain; }

class DialogGenerateAgain : public QDialog
{
public:
    explicit DialogGenerateAgain(const QString &configuration,
                                 const QString &defaultGeneratorId = QString{},
                                 QWidget *parent = nullptr);
    ~DialogGenerateAgain();
    int generationCount() const;
    QString extraPrompt() const;
    void setExtraPrompt(const QString &extra);
    QString videoGeneratorId() const;
    void setVideoGeneratorId(const QString &generatorId);

private:
    Ui::DialogGenerateAgain *ui;
};

#endif
