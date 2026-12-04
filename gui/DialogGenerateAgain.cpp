#include "DialogGenerateAgain.h"
#include "ui_DialogGenerateAgain.h"

#include <algorithm>

#include "model/videogen/AbstractVideoGenerator.h"

DialogGenerateAgain::DialogGenerateAgain(const QString &configuration,
                                         const QString &defaultGeneratorId,
                                         QWidget *parent)
    : QDialog(parent), ui(new Ui::DialogGenerateAgain)
{
    ui->setupUi(this);
    ui->labelConfiguration->setText(configuration);

    // Populate available video backends dynamically from the Recorder registry,
    // ordered by defaultPriority so primary backends appear first.
    const auto &generators = AbstractVideoGenerator::ALL_VIDEO_GENERATORS();
    QStringList orderedIds = generators.keys();
    std::sort(orderedIds.begin(), orderedIds.end(), [&generators](const QString &a, const QString &b) {
        const auto *ga = generators.value(a);
        const auto *gb = generators.value(b);
        const int pa = ga ? ga->defaultPriority() : 100;
        const int pb = gb ? gb->defaultPriority() : 100;
        if (pa != pb)
        {
            return pa < pb;
        }
        return a < b;
    });
    for (const QString &id : orderedIds)
    {
        if (const auto *gen = generators.value(id))
        {
            ui->comboVideoGenerator->addItem(gen->getName(), id);
        }
    }
    if (!defaultGeneratorId.isEmpty())
    {
        setVideoGeneratorId(defaultGeneratorId);
    }
}

DialogGenerateAgain::~DialogGenerateAgain()
{
    delete ui;
}

int DialogGenerateAgain::generationCount() const
{
    return ui->spinCount->value();
}

QString DialogGenerateAgain::extraPrompt() const
{
    return ui->lineEditExtraPrompt ? ui->lineEditExtraPrompt->text().trimmed() : QString{};
}

void DialogGenerateAgain::setExtraPrompt(const QString &extra)
{
    if (ui->lineEditExtraPrompt)
    {
        ui->lineEditExtraPrompt->setText(extra);
    }
}

QString DialogGenerateAgain::videoGeneratorId() const
{
    return ui->comboVideoGenerator ? ui->comboVideoGenerator->currentData().toString() : QString{};
}

void DialogGenerateAgain::setVideoGeneratorId(const QString &generatorId)
{
    if (!ui->comboVideoGenerator)
    {
        return;
    }
    const int idx = ui->comboVideoGenerator->findData(generatorId);
    if (idx >= 0)
    {
        ui->comboVideoGenerator->setCurrentIndex(idx);
    }
}
