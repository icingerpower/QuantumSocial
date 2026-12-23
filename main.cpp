#include "../common/workingdirectory/WorkingDirectoryManager.h"
#include "../common/workingdirectory/DialogOpenConfig.h"

#include "gui/MainWindow.h"

#include "model/PreferredHashtags.h"
#include "model/research/AutopilotCommand.h"
#include "model/research/ResearchCommand.h"
#include "model/world3d/World3dCommand.h"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>

namespace {

// Same subfolder name PaneGeneration looks in (see REFERENCE_IMAGES_SUBDIR)
// to ground the very first A/B property catalog in real images instead of
// the suggestion CLI inventing values from nothing.
const QString REFERENCE_IMAGES_SUBDIR = QStringLiteral("reference_images");

// A freshly picked/created working directory has nothing in it yet — that
// is the one moment it makes sense to offer this one-time setup step
// (asking again on every later launch would be noise).
bool isEmptyWorkingDir(const QDir &dir)
{
    return dir.exists()
        && dir.entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty();
}

// Copies every image file found at the top level of sourceFolder into
// <workingDir>/reference_images/. Returns how many were actually copied.
int copyReferenceImages(const QString &sourceFolder, const QDir &workingDir)
{
    QDir referenceDir{workingDir.absoluteFilePath(REFERENCE_IMAGES_SUBDIR)};
    referenceDir.mkpath(QStringLiteral("."));
    const QDir source{sourceFolder};
    int copied = 0;
    for (const QFileInfo &entry : source.entryInfoList(
             {QStringLiteral("*.png"), QStringLiteral("*.jpg"),
              QStringLiteral("*.jpeg"), QStringLiteral("*.webp")},
             QDir::Files))
    {
        if (QFile::copy(entry.absoluteFilePath(),
                         referenceDir.absoluteFilePath(entry.fileName())))
        {
            ++copied;
        }
    }
    return copied;
}

// Asked once on an empty working directory so every workspace is locked to one
// and only one brand (plus optional default categories) before any catalog import.
void offerWorkspaceBrandSetup(const QDir &workingDir)
{
    QDialog dlg;
    dlg.setWindowTitle(QObject::tr("Workspace Brand & Default Categories"));
    auto *root = new QVBoxLayout(&dlg);

    auto *intro = new QLabel(
        QObject::tr("Associate this working directory with one and only one Brand so imported "
                    "products stay focused and relevant.\n"
                    "You can also enter optional default categories (editable any time later in Settings)."),
        &dlg);
    intro->setWordWrap(true);
    root->addWidget(intro);

    auto *form = new QFormLayout;
    auto *editBrand = new QLineEdit(&dlg);
    editBrand->setPlaceholderText(QObject::tr("Single brand name, e.g. Pradize"));
    form->addRow(QObject::tr("Brand:"), editBrand);

    auto *editCategories = new QLineEdit(&dlg);
    editCategories->setPlaceholderText(
        QObject::tr("Optional, comma-separated (e.g. SHOES, BOOT, SANDAL) — leave empty for All"));
    form->addRow(QObject::tr("Default categories:"), editCategories);
    root->addLayout(form);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    if (auto *cancelBtn = buttons->button(QDialogButtonBox::Cancel))
    {
        cancelBtn->setText(QObject::tr("Skip for now"));
    }
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    root->addWidget(buttons);

    if (dlg.exec() != QDialog::Accepted)
    {
        return;
    }

    const QString brand = editBrand->text().trimmed();
    QStringList categories;
    for (const QString &part : editCategories->text().split(QLatin1Char(','), Qt::SkipEmptyParts))
    {
        const QString clean = part.trimmed();
        if (!clean.isEmpty() && !categories.contains(clean, Qt::CaseInsensitive))
        {
            categories.append(clean);
        }
    }
    if (brand.isEmpty() && categories.isEmpty())
    {
        return;
    }

    QSettings settings(workingDir.absoluteFilePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("Workspace/Brand"), brand);
    settings.setValue(QStringLiteral("Workspace/Categories"), categories);
    settings.sync();
}

// Offers to seed the new working directory's A/B property catalog with real
// images: asks for a folder, copies whatever it finds, and — since skipping
// this silently would leave every future generation guessing — makes the
// user explicitly confirm skipping it instead of just cancelling through.
void offerReferenceImageSetup(const QDir &workingDir)
{
    while (true)
    {
        const QString sourceFolder = QFileDialog::getExistingDirectory(nullptr,
            QObject::tr("Pick a folder of source images for property "
                        "initialization"),
            QString{}, QFileDialog::ShowDirsOnly);
        if (!sourceFolder.isEmpty())
        {
            const int copied = copyReferenceImages(sourceFolder, workingDir);
            if (copied == 0)
            {
                QMessageBox::warning(nullptr, QObject::tr("No images found"),
                    QObject::tr("No image files (.png/.jpg/.jpeg/.webp) were "
                        "found directly in that folder — pick another folder "
                        "or cancel to continue without reference images."));
                continue;
            }
            QMessageBox::information(nullptr, QObject::tr("Reference images copied"),
                QObject::tr("%1 image(s) copied — they will be used to seed "
                    "the A/B property catalog the first time you generate.")
                    .arg(copied));
            return;
        }
        if (QMessageBox::question(nullptr, QObject::tr("No reference images"),
                QObject::tr("Continue WITHOUT reference images? The A/B "
                    "property catalog will then start empty and be built up "
                    "from the CLI's own suggestions instead (you can still "
                    "add reference images later from the properties list — "
                    "right-click → \"Bootstrap from reference images...\")."))
            == QMessageBox::Yes)
        {
            return;
        }
        // No: the user wants to pick a folder after all — loop back.
    }
}

// Also asked once at first-run setup (editable any time after from Settings
// — see PaneSettings) because CLI-invented hashtags are pure guesswork with
// no engagement data behind them; a curated list up front means the very
// first suggested hooks already draw from something the user trusts.
void offerPreferredHashtagsSetup(const QDir &workingDir)
{
    bool accepted = false;
    const QString text = QInputDialog::getMultiLineText(nullptr,
        QObject::tr("Preferred hashtags"),
        QObject::tr("Optional: enter the hashtags you want the CLI to prefer "
            "when writing hooks/descriptions, instead of it inventing ones "
            "with no engagement data behind them (one per line, or separated "
            "by spaces/commas — editable any time later in Settings):"),
        QString{}, &accepted);
    if (!accepted)
    {
        return;
    }
    PreferredHashtags hashtags{workingDir.absolutePath()};
    hashtags.setHashtags(PreferredHashtags::parse(text));
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication::setOrganizationName("GRDF");
    QCoreApplication::setOrganizationDomain("grdf.fr");
    QCoreApplication::setApplicationName("QuantumSocial");
    if (argc > 1 && QString::fromLocal8Bit(argv[1]) == QLatin1String("research"))
    {
        QCoreApplication app(argc, argv);
        return ResearchCommand::run(app.arguments());
    }
    if (argc > 1 && QString::fromLocal8Bit(argv[1]) == QLatin1String("autopilot"))
    {
        QCoreApplication app(argc, argv);
        return AutopilotCommand::run(app.arguments());
    }
    if (argc > 1 && QString::fromLocal8Bit(argv[1]) == QLatin1String("world3d"))
    {
        QApplication app(argc, argv);
        return World3dCommand::run(app.arguments());
    }
#ifdef Q_OS_LINUX
    // Qt 6.8's FFmpeg backend enables VA-API hardware decoding by default, but
    // QVideoWidget on X11/GLX has no EGL zero-copy path so every frame must be
    // read back from GPU memory via vaSyncSurface(). Over repeated switches or
    // looping on Intel Arc/iHD, vaSyncSurface() can fail (-5) and cause
    // QVideoWindowPrivate::render() to crash on null/freed textures. Force clean
    // software decoding unless the user explicitly configured HW device types.
    if (!qEnvironmentVariableIsSet("QT_FFMPEG_DECODING_HW_DEVICE_TYPES"))
    {
        qputenv("QT_FFMPEG_DECODING_HW_DEVICE_TYPES", ",");
    }
#endif
    QApplication a(argc, argv);
    WorkingDirectoryManager::instance()->installDarkOrangePalette();

    DialogOpenConfig dialog;
    dialog.exec();
    if (dialog.wasRejected())
    {
        return 0;
    }

    if (isEmptyWorkingDir(WorkingDirectoryManager::instance()->workingDir()))
    {
        offerWorkspaceBrandSetup(WorkingDirectoryManager::instance()->workingDir());
        offerReferenceImageSetup(WorkingDirectoryManager::instance()->workingDir());
        offerPreferredHashtagsSetup(WorkingDirectoryManager::instance()->workingDir());
    }

    MainWindow w;
    w.show();
    return a.exec();
}
