#include "DialogStoryLab.h"
#include "model/world3d/World3dSchemas.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QFileInfo>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSaveFile>
#include <QSpinBox>
#include <QSplitter>
#include <QVBoxLayout>

DialogStoryLab::DialogStoryLab(const World3d::World3dConfig &config, const QString &projectDir,
                               bool canAdopt, QWidget *parent)
    : QDialog(parent), m_worker(new QProcess(this))
{
    setWindowTitle(tr("Story Lab — compare scripts before rendering"));
    resize(1060, 750);
    auto *layout = new QVBoxLayout(this);
    auto *info = new QLabel(this);
    info->setWordWrap(true);
    layout->addWidget(info);
    auto *options = new QHBoxLayout;
    layout->addLayout(options);
    auto *writer = new QComboBox(this);
    auto *reviewer = new QComboBox(this);
    for (auto *combo : {writer, reviewer})
    {
        combo->addItem(tr("Codex"), QStringLiteral("codex"));
        combo->addItem(tr("Gemini Neon (low) via agy"), QStringLiteral("agy"));
    }
    reviewer->setCurrentIndex(1);
    auto *repairs = new QSpinBox(this);
    repairs->setRange(0, 2);
    repairs->setValue(0);
    repairs->setToolTip(tr("Stop as soon as the revised script passes. The second retry compares three new openings."));
    auto *strategy = new QComboBox(this);
    strategy->setObjectName(QStringLiteral("storyLabStrategy"));
    strategy->addItem(tr("Compare workflows — include experimental variants"), QStringLiteral("compare"));
    if (config.totalParts > 1)
    {
        strategy->addItem(tr("Story room — four specialists, two first-time listeners and a blind vote"), QStringLiteral("room"));
        strategy->addItem(tr("Compare Clarity and Story room"), QStringLiteral("roomCompare"));
        strategy->addItem(tr("Continuity — repair up to eight lines of Clarity after a listener explains the plot"),
                          QStringLiteral("continuity"));
        strategy->addItem(tr("Opening first"), QStringLiteral("staged"));
        strategy->addItem(tr("Audition — choose among three Part 1 drafts, then finish the story"), QStringLiteral("audition"));
        strategy->addItem(tr("Rehearsal — try three ways to play the winning pilot’s opening"), QStringLiteral("rehearsal"));
        strategy->addItem(tr("Compare final edits — original, Grounded and up to five line changes, with a blind vote"),
                          QStringLiteral("finalists"));
        strategy->addItem(tr("Clarity — try a new opening exchange after the five-line edit"), QStringLiteral("clarity"));
    }
    strategy->addItem(tr("Grounded — check the revised story for believable choices and consequences"), QStringLiteral("grounded"));
    strategy->addItem(tr("Plan and revise — one draft with reader feedback"), QStringLiteral("revised"));
    strategy->setCurrentIndex(strategy->count() - 1);
    layout->addWidget(strategy);
    auto *secondReader = new QCheckBox(tr("Check finished drafts with the other reviewer as well (+3 text calls per draft)"), this);
    secondReader->setObjectName(QStringLiteral("storyLabSecondReader"));
    secondReader->setToolTip(tr("The second reviewer sees the same excerpts. The original score and blind vote stay unchanged."));
    layout->addWidget(secondReader);
    auto *run = new QPushButton(tr("Run / resume test"), this);
    run->setObjectName(QStringLiteral("storyLabRun"));
    auto *stop = new QPushButton(tr("Stop"), this);
    stop->setEnabled(false);
    options->addWidget(new QLabel(tr("Writer"), this));
    options->addWidget(writer);
    options->addWidget(new QLabel(tr("Reviewer"), this));
    options->addWidget(reviewer);
    options->addWidget(new QLabel(tr("Extra retries"), this));
    options->addWidget(repairs);
    options->addStretch();
    options->addWidget(run);
    options->addWidget(stop);

    auto *choices = new QComboBox(this);
    choices->setObjectName(QStringLiteral("storyLabCandidates"));
    layout->addWidget(choices);
    auto *split = new QSplitter(this);
    auto *script = new QPlainTextEdit(split);
    auto *notes = new QPlainTextEdit(split);
    script->setReadOnly(true);
    notes->setReadOnly(true);
    script->setPlaceholderText(tr("Enter your idea in Setup, then run a test or open a saved results.json."));
    notes->setPlaceholderText(tr("Each review shows what the viewer understood and what needs work."));
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);
    layout->addWidget(split, 1);
    auto *log = new QPlainTextEdit(this);
    log->setReadOnly(true);
    log->setMaximumHeight(74);
    log->setMaximumBlockCount(40);
    layout->addWidget(log);
    auto *buttons = new QHBoxLayout;
    layout->addLayout(buttons);
    auto *open = new QPushButton(tr("Open results…"), this);
    auto *use = new QPushButton(tr("Use selected script"), this);
    use->setObjectName(QStringLiteral("storyLabUse"));
    use->setEnabled(false);
    auto *close = new QPushButton(tr("Close"), this);
    buttons->addWidget(open);
    auto *hint = new QLabel(canAdopt ? tr("Using a script saves it for Step 3.") :
                                       tr("Existing script or scenes. Use an empty project to adopt a script."), this);
    hint->setWordWrap(true);
    buttons->addWidget(hint, 1);
    buttons->addWidget(use);
    buttons->addWidget(close);

    QJsonObject topic{{"id", "studio"}, {"idea", config.idea}, {"need", config.socialNeedId},
                      {"mechanism", config.narrativeMechanismId}, {"direction", config.openingIdea}};
    if (!config.storyTemplateDnaBrief.trimmed().isEmpty())
    {
        topic.insert(QStringLiteral("storyDna"), config.storyTemplateDnaBrief.trimmed());
    }
    const QByteArray input = QJsonDocument(QJsonArray{topic}).toJson();
    const QStringList timing{QStringLiteral("--parts"), QString::number(config.totalParts),
                             QStringLiteral("--seconds"), QString::number(config.targetDurationSec),
                             QStringLiteral("--dialogue"), QString::number(config.dialoguePct)};
    const QString id = QString::fromLatin1(QCryptographicHash::hash(
        input + timing.join(' ').toUtf8(), QCryptographicHash::Sha256).toHex().left(16));
    const QString dir = QDir(projectDir).filePath(QStringLiteral("story_lab/") + id);
    const QString resultPath = dir + QStringLiteral("/results.json");
    const auto supportsRepairs = [strategy]() {
        return strategy->currentData() == QStringLiteral("revised") || strategy->currentData() == QStringLiteral("compare");
    };
    const auto explainStrategy = [=]() {
        repairs->setEnabled(supportsRepairs());
        const QString mode = strategy->currentData().toString();
        const bool compare = mode == QStringLiteral("compare");
        const bool finalists = mode == QStringLiteral("finalists");
        const bool grounded = mode == QStringLiteral("grounded");
        const bool clarity = mode == QStringLiteral("clarity");
        const bool roomCompare = mode == QStringLiteral("roomCompare");
        const bool continuity = mode == QStringLiteral("continuity");
        QString estimate;
        if (compare)
            estimate = config.totalParts > 1 ? tr("A full comparison can use over 60 text calls.") : tr("About 18 text calls.");
        else if (mode == QStringLiteral("room") || roomCompare)
            estimate = tr("About %1 text calls. Compare the specialist draft (Room) with the edit after listener feedback (Listener).")
                       .arg(roomCompare ? 36 : 24);
        else if (continuity)
            estimate = tr("About 27 text calls from scratch, or 6 more after Clarity. Includes a blind vote.");
        else if (mode == QStringLiteral("staged"))
            estimate = tr("6 to 10 text calls.");
        else
        {
            const int calls = clarity ? 21 : finalists ? 18 : (grounded || mode == QStringLiteral("rehearsal")) ? 13
                              : mode == QStringLiteral("audition") ? 8 : 9;
            estimate = tr("About %1 text calls.").arg(calls);
        }
        if (writer->currentData() == QStringLiteral("codex") && (compare || grounded || finalists || clarity || roomCompare || continuity))
            estimate += tr(" The Grounded edit uses high reasoning and may take several minutes.");
        if (writer->currentData() == QStringLiteral("codex") && (mode == QStringLiteral("room") || roomCompare))
            estimate += tr(" The specialist edit uses medium reasoning.");
        if (supportsRepairs() && repairs->value())
            estimate += tr(" Extra retries use additional calls.");
        info->setText(estimate + tr(" This uses the selected CLI accounts’ text quota. The opening review estimates 15 seconds. No video is rendered."));
    };
    connect(strategy, &QComboBox::currentIndexChanged, this, explainStrategy);
    connect(writer, &QComboBox::currentIndexChanged, this, explainStrategy);
    connect(repairs, &QSpinBox::valueChanged, this, explainStrategy);
    explainStrategy();
    const bool ready = !projectDir.isEmpty() && !config.idea.trimmed().isEmpty();
    run->setEnabled(ready);
    if (!ready) log->appendPlainText(tr("Select a project and enter an idea in Setup to run a test."));

    connect(choices, &QComboBox::currentIndexChanged, this, [=, this]() {
        m_selection = choices->currentData().toJsonObject();
        script->setPlainText(m_selection.value("script").toString());
        QStringList lines;
        const auto vote = m_selection.value("screening").toObject();
        if (!vote.isEmpty())
        {
            lines << tr("Blind Part 2 pick · %1").arg(vote.value("winner").toString())
                  << vote.value("why").toString() << vote.value("concern").toString() << QString();
        }
        lines << tr("A pass requires 80/100 and at least 7 for stakes, bond, pressure, hope, ending and payoff.") << QString();
        for (const QString &role : {QStringLiteral("opening"), QStringLiteral("episode"), QStringLiteral("arc")})
        {
            const auto review = m_selection.value("reviews").toObject().value(role).toObject();
            if (review.isEmpty()) continue;
            const auto scores = review.value("scores").toObject();
            QStringList values;
            for (auto it = scores.begin(); it != scores.end(); ++it)
                values << it.key() + " " + QString::number(it.value().toInt());
            lines << role.toUpper() + "   " + values.join(" · ") << review.value("evidence").toString()
                  << review.value("fix").toString() << QString();
        }
        const auto second = m_selection.value("secondReader").toObject();
        if (!second.isEmpty())
        {
            lines << tr("Second review · %1 · %2/100")
                     .arg(second.value("provider").toString()).arg(second.value("score").toDouble());
            const auto reviews = second.value("reviews").toObject();
            for (const auto &role : {QStringLiteral("opening"), QStringLiteral("episode"), QStringLiteral("arc")})
                lines << reviews.value(role).toObject().value("evidence").toString();
            lines << QString();
        }
        const auto specialists = m_selection.value("specialists").toObject();
        if (!specialists.isEmpty())
        {
            lines << tr("Specialist notes before editing");
            for (auto it = specialists.begin(); it != specialists.end(); ++it)
                lines << it.key().toUpper() + " · " + it.value().toString();
            lines << QString();
        }
        const auto recall = m_selection.value("recallBeforeEdit").toObject();
        if (!recall.isEmpty())
        {
            lines << tr("What the listeners understood before the last edit");
            for (const auto &role : {QStringLiteral("opening"), QStringLiteral("episode")})
            {
                const auto answers = recall.value(role).toObject();
                for (auto it = answers.begin(); it != answers.end(); ++it)
                    lines << it.key() + " · " + it.value().toString();
            }
        }
        notes->setPlainText(lines.join('\n'));
        use->setEnabled(canAdopt && m_worker->state() == QProcess::NotRunning && !script->toPlainText().trimmed().isEmpty());
    });
    const auto load = [=](const QString &path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return;
        const auto data = QJsonDocument::fromJson(file.readAll()).object();
        const auto settings = data.value("settings").toObject();
        choices->clear();
        double best = -1;
        for (const auto &value : data.value("results").toArray())
        {
            auto row = value.toObject();
            if (row.value("mode") == "adaptive" || row.value("script").toString().isEmpty()) continue;
            row.insert("settings", settings);
            const double score = row.value("score").toDouble();
            const bool pass = row.value("passed").toBool();
            const bool preferred = row.value("screening").toObject().value("winner").toString() == row.value("mode").toString();
            const auto label = preferred ? tr("Reader pick · ") : QString{};
            choices->addItem(label + tr("%1 / 100  ·  %2  ·  %3  ·  %4")
                                 .arg(score).arg(pass ? tr("Pass") : tr("Needs work"),
                                                 row.value("mode").toString(), row.value("title").toString()), row);
            const double priority = score + (pass ? 100 : 0) + (preferred ? 200 : 0);
            if (priority > best)
            {
                best = priority;
                choices->setCurrentIndex(choices->count() - 1);
            }
        }
        if (!choices->count()) log->appendPlainText(tr("No completed candidates in this report."));
    };
    connect(open, &QPushButton::clicked, this, [=, this]() {
        load(QFileDialog::getOpenFileName(this, tr("Open Story Lab results"), projectDir, tr("Results (results.json)")));
    });
    connect(use, &QPushButton::clicked, this, [this]() {
        if (!m_selection.isEmpty() && m_worker->state() == QProcess::NotRunning) accept();
    });
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    const auto busy = [=](bool active) {
        for (QWidget *widget : QList<QWidget *>{writer, reviewer, strategy, secondReader, open, choices, close})
            widget->setEnabled(!active);
        repairs->setEnabled(!active && supportsRepairs());
        stop->setEnabled(active);
        run->setEnabled(ready && !active);
        use->setEnabled(!active && canAdopt && !script->toPlainText().isEmpty());
    };
    connect(run, &QPushButton::clicked, this, [=, this]() {
        const QString path = dir + QStringLiteral("/topic.json");
        QSaveFile file(path);
        if (!QDir().mkpath(dir) || !file.open(QIODevice::WriteOnly) || file.write(input) != input.size() || !file.commit())
        {
            log->appendPlainText(tr("Failed to save experiment input."));
            return;
        }
        busy(true);
        log->appendPlainText(tr("Running text reviews…"));
        QStringList args{QStringLiteral(WORLD3D_SCRIPT_DIR "/story_lab.py"), "--topics", path, "--output", dir,
                         "--writer", writer->currentData().toString(), "--reviewer", reviewer->currentData().toString(),
                         "--repairs", QString::number(supportsRepairs() ? repairs->value() : 0)};
        if (secondReader->isChecked()) args << QStringLiteral("--second-reader");
        args << QStringLiteral("--modes");
        if (strategy->currentIndex() == 0)
        {
            args << QStringLiteral("direct") << QStringLiteral("planned") << QStringLiteral("revised") << QStringLiteral("grounded");
            if (config.totalParts > 1)
                args << QStringLiteral("staged") << QStringLiteral("polished") << QStringLiteral("audition")
                     << QStringLiteral("rehearsal") << QStringLiteral("recut") << QStringLiteral("pickups") << QStringLiteral("clarity")
                     << QStringLiteral("room") << QStringLiteral("listener") << QStringLiteral("continuity");
            args << QStringLiteral("--audience");
        }
        else if (strategy->currentData() == QStringLiteral("room") || strategy->currentData() == QStringLiteral("roomCompare"))
        {
            if (strategy->currentData() == QStringLiteral("roomCompare")) args << QStringLiteral("clarity");
            args << QStringLiteral("room") << QStringLiteral("listener") << QStringLiteral("--audience");
        }
        else if (strategy->currentData() == QStringLiteral("continuity"))
        {
            args << QStringLiteral("clarity") << QStringLiteral("continuity") << QStringLiteral("--audience");
        }
        else if (strategy->currentData() == QStringLiteral("finalists"))
        {
            args << QStringLiteral("revised") << QStringLiteral("grounded") << QStringLiteral("pickups")
                 << QStringLiteral("--audience");
        }
        else if (strategy->currentData() == QStringLiteral("clarity"))
        {
            args << QStringLiteral("revised") << QStringLiteral("grounded") << QStringLiteral("pickups") << QStringLiteral("clarity");
        }
        else if (strategy->currentData() == QStringLiteral("grounded"))
        {
            args << QStringLiteral("revised") << QStringLiteral("grounded");
        }
        else if (strategy->currentData() == QStringLiteral("rehearsal"))
        {
            args << QStringLiteral("audition") << QStringLiteral("rehearsal");
        }
        else
        {
            args << strategy->currentData().toString();
        }
        m_worker->start(QStringLiteral("python3"), args + timing);
    });
    connect(stop, &QPushButton::clicked, m_worker, &QProcess::terminate);
    m_worker->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_worker, &QProcess::readyReadStandardOutput, this, [=, this]() {
        log->appendPlainText(QString::fromUtf8(m_worker->readAllStandardOutput()).trimmed());
    });
    connect(m_worker, &QProcess::errorOccurred, this, [=, this](QProcess::ProcessError) {
        log->appendPlainText(m_worker->errorString());
        busy(false);
    });
    connect(m_worker, &QProcess::finished, this, [=](int code, QProcess::ExitStatus status) {
        busy(false);
        if (code == 0 && status == QProcess::NormalExit) load(resultPath);
        else log->appendPlainText(tr("Test stopped. Resume to reuse completed steps."));
    });
    if (ready && QFileInfo::exists(resultPath)) load(resultPath);
}

void DialogStoryLab::reject()
{
    if (m_worker->state() != QProcess::NotRunning)
    {
        m_worker->terminate();
        return;
    }
    QDialog::reject();
}
