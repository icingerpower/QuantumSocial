#include "PaneGeneration.h"
#include "../WidgetWorld3dStudio.h"
#include "../generation/World3dGenerationMethodUi.h"
#include "model/TableProjects.h"
#include "model/videogen/VideoClipProcessing.h"
#include "model/videos/CreativeCaptionService.h"
#include "model/world3d/World3dGenerationMethod.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDesktopServices>
#include <QFile>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressDialog>
#include <QPointer>
#include <QTemporaryDir>
#include <QToolBox>
#include <QUrl>
#include <algorithm>

namespace
{
struct Cut
{
    int part = 0;
    int opening = -1;
    QString code;
    QString video;
    bool published = false;
    bool hasPublication = false;
};

QString cutName(int part, int opening)
{
    QString name = part ? QObject::tr("Part %1").arg(part) : QObject::tr("All parts combined");
    if (opening >= 0) name += QObject::tr(" · Begin %1").arg(opening + 1);
    return name;
}
}

void PaneGeneration::notifyCreativeGenerated(const QString &shortCode)
{
    const int row = currentProjectRow();
    const auto *record = m_videos->recordFromShortCode(shortCode);
    if (record && row >= 0 && record->projectId == m_projects->projectId(row)
        && m_projects->projectType(row) == QLatin1String("world_3d"))
    {
        _showWorld3dParts(shortCode);
        return;
    }
    emit creativeGenerated(shortCode);
}

void PaneGeneration::_showWorld3dParts(const QString &preferredCode)
{
    const int row = currentProjectRow();
    if (row < 0 || m_projects->projectType(row) != QLatin1String("world_3d")) return;
    const QUuid projectId = m_projects->projectId(row);
    auto *studio = qobject_cast<WidgetWorld3dStudio *>(m_workspaceWidgets.value("world_3d"));
    if (!studio) return;
    studio->stopPlayback();
    _releaseMediaPlayer();
    World3d::World3dProductionWorkflow workflow;
    workflow.setProjectDir(m_projects->projectDir(row).absolutePath());
    const auto &state = workflow.state();
    const int total = qMax(1, state.config.totalParts);

    auto *page = new QWidget(studio);
    page->setObjectName("world3dPartsPage");
    auto *layout = new QHBoxLayout(page);
    auto *box = new QToolBox(page);
    box->setObjectName("toolBoxWorld3dParts");
    box->setMinimumWidth(255);
    layout->addWidget(box, 1);
    auto *detail = new QVBoxLayout;
    layout->addLayout(detail, 2);
    auto *title = new QLabel(page);
    title->setStyleSheet("font-weight: bold; font-size: 16px;");
    auto *status = new QLabel(page);
    status->setWordWrap(true);
    detail->addWidget(title);
    detail->addWidget(status);
    auto *buttons = new QHBoxLayout;
    auto *save = new QPushButton(tr("Save this version"), page);
    auto *watch = new QPushButton(tr("Watch video"), page);
    auto *folder = new QPushButton(tr("Open folder"), page);
    auto *hooks = new QPushButton(tr("Generate / edit hook, description && hashtags…"), page);
    hooks->setObjectName("buttonWorld3dHooks");
    for (auto *button : {save, watch, folder}) buttons->addWidget(button);
    buttons->addStretch();
    detail->addLayout(buttons);
    detail->addWidget(hooks);
    const auto textField = [&](const QString &heading, const QString &copyLabel, int stretch) {
        auto *bar = new QHBoxLayout;
        auto *copy = new QPushButton(copyLabel, page);
        auto *text = new QPlainTextEdit(page);
        text->setReadOnly(true);
        bar->addWidget(new QLabel(heading, page));
        bar->addStretch();
        bar->addWidget(copy);
        detail->addLayout(bar);
        detail->addWidget(text, stretch);
        connect(copy, &QPushButton::clicked, text, [text]() {
            QApplication::clipboard()->setText(text->toPlainText());
        });
        connect(text, &QPlainTextEdit::textChanged, copy, [copy, text]() {
            copy->setEnabled(!text->toPlainText().trimmed().isEmpty());
        });
        copy->setEnabled(false);
        return text;
    };
    auto *hook = textField(tr("Hook / title"), tr("Copy hook"), 1);
    auto *caption = textField(tr("Description and hashtags"), tr("Copy caption + tags"), 2);
    auto *automatic = new QCheckBox(tr("Allow auto-publishing for this version only"), page);
    automatic->setObjectName("checkWorld3dAutoPublish");
    auto *published = new QPushButton(page);
    detail->addWidget(automatic);
    detail->addWidget(published);

    // Saved versions keep their own short codes and caption files, even if the
    // working project has since switched to a different opening.
    QMap<int, QList<Cut>> groups;
    for (int p = 1; p <= total; ++p) groups.insert(p, {});
    for (const auto *record : m_videos->recordsForProject(projectId))
    {
        const QDir dir = m_projects->generationDir(row, record->shortCode, false);
        QFile file(dir.filePath("creative_dna.json"));
        if (!file.open(QIODevice::ReadOnly)) continue;
        const auto dna = QJsonDocument::fromJson(file.readAll()).object();
        const QString delivery = dna.value("deliveryPart").toString();
        const int part = delivery.startsWith("part") ? delivery.mid(4).toInt() : (total == 1 ? 1 : 0);
        const int opening = part <= 1 && (dna.value("numberOfBegins").toInt() > 1 || !state.beginVariants.isEmpty())
            ? dna.value("selectedBeginIndex").toInt(0) : -1;
        const QString video = dir.filePath(delivery.startsWith("part")
            ? "world3d_" + delivery + ".mp4" : QStringLiteral("world3d_video.mp4"));
        const QString path = QFileInfo::exists(video) ? video : QString{};
        groups[part].append({part, opening, record->shortCode, path,
                             record->published || !record->publications.isEmpty(), !record->publications.isEmpty()});
    }
    const auto addReady = [&](int part, int opening, const QString &path) {
        auto &cuts = groups[part];
        for (const auto &cut : cuts)
            if (cut.opening == opening && !cut.video.isEmpty()) return;
        cuts.append({part, opening, {}, path});
    };
    for (int p = 1; p <= total; ++p)
    {
        const QString path = workflow.finishedPartPath(p);
        if (p == 1 && !state.beginVariants.isEmpty())
        {
            for (int i = 0; i < state.beginVariants.size(); ++i)
            {
                if (state.beginVariants[i].decision == World3d::OpeningDecision::Rejected) continue;
                if (i == state.activeBeginIndex() && !path.isEmpty()) addReady(p, i, path);
                else if (!workflow.finishedOpeningClips(i).isEmpty()) addReady(p, i, {});
            }
        }
        else if (!path.isEmpty()) addReady(p, -1, path);
    }
    QList<Cut> cuts;
    int preferredPage = 0;
    QList<int> order = groups.keys();
    if (order.removeOne(0)) order.append(0);
    for (int part : order)
    {
        auto *list = new QListWidget(box);
        auto &versions = groups[part];
        std::stable_sort(versions.begin(), versions.end(), [](const Cut &a, const Cut &b) {
            return a.opening < b.opening;
        });
        QString heading = cutName(part, -1);
        heading += versions.isEmpty() ? tr(" · Not ready") : versions.size() == 1
            ? tr(" · 1 version") : tr(" · %1 versions").arg(versions.size());
        int selected = 0;
        for (const auto &cut : versions)
        {
            QString label = cut.opening >= 0 ? tr("Begin %1").arg(cut.opening + 1) : tr("Video");
            if (!cut.code.isEmpty()) label += "  ·  " + cut.code;
            const bool enabled = !cut.code.isEmpty() && World3dGenerationMethod::autoPublishEnabled(
                m_projects->generationDir(row, cut.code, false), cut.code);
            label += "\n" + (cut.published ? tr("Published") : cut.code.isEmpty() ? tr("Ready to save")
                : enabled ? tr("Auto-publish enabled") : tr("Manual only"));
            auto *item = new QListWidgetItem(label, list);
            item->setData(Qt::UserRole, int(cuts.size()));
            if (!preferredCode.isEmpty() && preferredCode == cut.code)
            {
                preferredPage = box->count();
                selected = list->count() - 1;
            }
            cuts.append(cut);
        }
        list->setCurrentRow(selected);
        box->addItem(list, heading);
    }
    box->setCurrentIndex(preferredPage);
    const auto current = [box, cuts]() -> Cut {
        auto *list = qobject_cast<QListWidget *>(box->currentWidget());
        if (!list || !list->currentItem()) return {};
        return cuts.value(list->currentItem()->data(Qt::UserRole).toInt());
    };
    const auto refresh = [=, this]() {
        const Cut cut = current();
        const bool saved = !cut.code.isEmpty();
        const bool ready = saved || cut.part > 0;
        title->setText(ready ? cutName(cut.part, cut.opening) : box->itemText(box->currentIndex()));
        QString h, desc;
        bool enabled = false;
        if (saved)
        {
            const QDir dir = m_projects->generationDir(m_projects->rowOfId(projectId), cut.code, false);
            CreativeCaptionService::readHookDescriptionFile(dir, &h, &desc);
            enabled = World3dGenerationMethod::autoPublishEnabled(dir, cut.code);
        }
        status->setText(!ready ? tr("Finish this part in 3D World Studio when you are ready.")
            : !saved ? tr("Save this cut for manual publishing. Other openings and later parts stay separate.")
            : cut.video.isEmpty() ? tr("Video file missing. Open the folder to check this version.")
            : cut.published ? tr("Marked published.")
            : enabled ? tr("This version is eligible for the automatic workflow.")
            : h.isEmpty() && desc.isEmpty() ? tr("Manual only. Generate a hook, description and hashtags for this version below.")
            : tr("Manual only. Copy the text below and upload the video yourself."));
        hook->setPlainText(h);
        caption->setPlainText(desc);
        save->setVisible(ready && !saved);
        save->setText(tr("Save %1").arg(cutName(cut.part, cut.opening)));
        watch->setEnabled(!cut.video.isEmpty());
        folder->setEnabled(saved);
        hooks->setEnabled(saved);
        automatic->setEnabled(saved && (enabled || (!cut.published && !cut.video.isEmpty())));
        automatic->setChecked(enabled);
        published->setText(cut.published ? tr("Undo published mark") : tr("Mark published"));
        published->setVisible(!cut.hasPublication);
        published->setEnabled(saved);
    };
    connect(box, &QToolBox::currentChanged, page, refresh);
    for (int i = 0; i < box->count(); ++i)
        connect(qobject_cast<QListWidget *>(box->widget(i)), &QListWidget::currentRowChanged, page, refresh);
    const auto activeRow = [this, projectId]() {
        const int r = currentProjectRow();
        return r >= 0 && m_projects->projectId(r) == projectId ? r : -1;
    };
    connect(watch, &QPushButton::clicked, page, [current]() {
        QDesktopServices::openUrl(QUrl::fromLocalFile(current().video));
    });
    connect(folder, &QPushButton::clicked, page, [=, this]() {
        if (activeRow() >= 0)
            QDesktopServices::openUrl(QUrl::fromLocalFile(m_projects->generationDir(activeRow(), current().code, false).absolutePath()));
    });
    connect(hooks, &QPushButton::clicked, page, [=, this]() {
        if (activeRow() < 0) return;
        QPointer<QWidget> guard(page);
        _openHooksDialogForGeneration(activeRow(), current().code, true);
        if (guard && activeRow() >= 0) refresh();
    });
    connect(automatic, &QCheckBox::clicked, page, [=, this](bool enabled) {
        if (activeRow() < 0) return;
        const auto cut = current();
        const auto dir = m_projects->generationDir(activeRow(), cut.code, false);
        if (!World3dGenerationMethod::setAutoPublishEnabled(dir, cut.code, enabled))
            QMessageBox::warning(page, tr("Publishing"), tr("Could not save this version’s publishing preference."));
        _showWorld3dParts(cut.code);
        emit creativeGenerated(cut.code);
    });
    connect(published, &QPushButton::clicked, page, [=, this]() {
        if (activeRow() < 0) return;
        const auto cut = current();
        const auto *record = m_videos->recordFromShortCode(cut.code);
        if (!record || record->projectId != projectId || !record->publications.isEmpty()) return;
        m_videos->setPublished(record->id, !record->published);
        _refreshGenerationsView(activeRow());
        _showWorld3dParts(cut.code);
        emit creativeGenerated(cut.code);
    });
    connect(save, &QPushButton::clicked, page, [=, this]() {
        if (activeRow() < 0) return;
        const auto cut = current();
        m_saveWorld3dTask = std::make_unique<QCoro::Task<void>>(_saveWorld3dCut(projectId, cut.part, cut.opening));
    });
    refresh();
    studio->showPublishingContent(page);
}

QCoro::Task<void> PaneGeneration::_saveWorld3dCut(QUuid projectId, int part, int opening)
{
    const int row = m_projects->rowOfId(projectId);
    if (row < 0) co_return;
    World3d::World3dProductionWorkflow workflow;
    workflow.setProjectDir(m_projects->projectDir(row).absolutePath());
    const auto &state = workflow.state();
    const bool alternate = opening >= 0 && opening != state.activeBeginIndex();
    QString path = alternate ? QString{} : workflow.finishedPartPath(part);
    const bool assemble = part == 1 && opening >= 0 && path.isEmpty();
    QTemporaryDir directory;
    if (assemble)
    {
        const auto clips = workflow.finishedOpeningClips(opening);
        if (clips.isEmpty() || !directory.isValid())
        {
            QMessageBox::warning(this, tr("Assembly failed"), clips.isEmpty()
                ? tr("This opening no longer has all its finished clips.") : directory.errorString());
            co_return;
        }
        QPointer<PaneGeneration> owner(this);
        QProgressDialog progress(tr("Assembling %1…").arg(cutName(part, opening)), tr("Cancel"), 0, 0);
        progress.setWindowModality(Qt::ApplicationModal);
        progress.show();
        const auto result = co_await VideoClipProcessing::merge(clips, directory.filePath("cut.mp4"),
            [owner, &progress]() { return owner && !progress.wasCanceled(); });
        if (!owner || progress.wasCanceled()) co_return;
        progress.hide();
        if (!result.error.isEmpty())
        {
            QMessageBox::warning(this, tr("Assembly failed"), result.error);
            co_return;
        }
        path = result.path;
    }
    if (row != currentProjectRow() || row != m_projects->rowOfId(projectId)) co_return;
    const QString delivery = state.config.totalParts == 1 ? QStringLiteral("full") : QStringLiteral("part%1").arg(part);
    const QString code = World3dGenerationMethodUi::finalizeWorld3dCreative(
        *this, row, projectId, path, state, delivery, assemble ? opening : -1);
    if (code.isEmpty()) QMessageBox::warning(this, tr("Save failed"), tr("Could not save this video."));
}
