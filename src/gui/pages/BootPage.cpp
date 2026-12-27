#include "gui/pages/BootPage.h"

#include "core/common/Units.h"
#include "gui/Async.h"
#include "gui/dialogs/OperationDialog.h"
#include "gui/pages/StoragePage.h"
#include "gui/widgets/PartitionEditor.h"

#include <QCheckBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QLineEdit>
#include <QRadioButton>
#include <QSpinBox>

namespace usk {

BootPage::BootPage(AppModel& model, QWidget* parent)
    : ScrollPage(tr("Bootable drive"), tr("Installs a system on a USB drive from an ISO or a disk image."), parent),
      m_model(model)
{
    auto* image = new Card(tr("1. Image"));
    auto* row = new QHBoxLayout;
    m_path = new QLineEdit;
    m_path->setObjectName("image");
    m_path->setPlaceholderText(tr("ISO or disk image, even compressed (gz, xz, zst, bz2)"));
    m_path->setAccessibleName(tr("Image"));
    auto* browse = new QPushButton(tr("Browse…"));
    row->addWidget(m_path, 1);
    row->addWidget(browse);
    image->body()->addLayout(row);
    m_information = mutedLabel(tr("No image is selected."));
    m_information->setObjectName("imageInformation");
    image->body()->addWidget(m_information);
    m_checksum = new QLineEdit;
    m_checksum->setPlaceholderText(tr("SHA-256 checksum published with the image (recommended)"));
    m_checksum->setAccessibleName(tr("Checksum"));
    image->body()->addWidget(m_checksum);
    body()->addWidget(image);

    auto* mode = new Card(tr("2. Method"));
    m_copy = new QRadioButton(tr("Byte copy: identical to the image, the most reliable"));
    m_copy->setObjectName("byteCopy");
    m_live = new QRadioButton(tr("Live drive: files on a normal partition, with optional persistence"));
    m_live->setObjectName("live");
    m_copy->setChecked(true);
    m_verify = new QCheckBox(tr("Read the drive again after the copy and compare it"));
    m_verify->setChecked(true);
    mode->body()->addWidget(m_copy);
    mode->body()->addWidget(m_verify);
    mode->body()->addWidget(m_live);
    m_liveOptions = new QWidget;
    auto* form = new QFormLayout(m_liveOptions);
    form->setContentsMargins(24, 0, 0, 0);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    m_label = new QLineEdit("LIVE");
    m_label->setMaxLength(11);
    form->addRow(tr("Name of the drive"), m_label);
    m_bios = new QCheckBox(tr("Also start on computers without UEFI (GRUB)"));
    m_bios->setChecked(true);
    form->addRow(m_bios);
    m_persistence = new QCheckBox(tr("Keep the files and the settings between two starts"));
    m_persistence->setObjectName("persistence");
    form->addRow(m_persistence);
    m_persistenceSize = new QSpinBox;
    m_persistenceSize->setRange(1, 1024);
    m_persistenceSize->setValue(4);
    m_persistenceSize->setSuffix(" GiB");
    form->addRow(tr("Persistent partition"), m_persistenceSize);
    m_encryption = new EncryptionEditor(true);
    form->addRow(tr("Protection of the persistence"), m_encryption);
    m_data = new QCheckBox(tr("Use the rest of the drive for files that every system can read"));
    form->addRow(m_data);
    mode->body()->addWidget(m_liveOptions);
    body()->addWidget(mode);

    auto* drive = new Card(tr("3. Drive"), tr("The whole content of the drive is replaced."));
    m_drives = new DriveSelector(model);
    drive->body()->addWidget(m_drives);
    m_create = primaryButton(tr("Create the drive…"));
    m_create->setObjectName("create");
    drive->body()->addWidget(buttonRow({m_create}));
    body()->addWidget(drive);
    body()->addStretch();

    connect(browse, &QPushButton::clicked, this, [this] {
        const auto path =
            QFileDialog::getOpenFileName(this, tr("Select an image"), {},
                                         tr("Images (*.iso *.img *.raw *.dd *.gz *.xz *.zst *.bz2);;All files (*)"));
        if (!path.isEmpty()) {
            setImage(path);
        }
    });
    connect(m_path, &QLineEdit::editingFinished, this, [this] {
        if (!m_path->text().isEmpty() && (!m_image || m_image->path != m_path->text())) {
            setImage(m_path->text());
        }
    });
    for (auto* button : {m_copy, m_live}) {
        connect(button, &QRadioButton::toggled, this, &BootPage::updateOptions);
    }
    connect(m_persistence, &QCheckBox::toggled, this, &BootPage::updateOptions);
    connect(m_drives, &DriveSelector::driveChanged, this, &BootPage::updateOptions);
    connect(m_create, &QPushButton::clicked, this, &BootPage::create);
    updateOptions();
}

void BootPage::setImage(const QString& path)
{
    m_path->setText(path);
    m_image.reset();
    m_information->setText(tr("Reading the image…"));
    updateOptions();
    runAsync(
        this, [path] { return inspectImage(path); }, [this](const Result<ImageInfo>& info) { showImage(info); });
}

void BootPage::showImage(const Result<ImageInfo>& info)
{
    if (!info) {
        m_information->setText(info.error().localized());
        updateOptions();
        return;
    }
    m_image = *info;
    QStringList facts{info->familyName(), formatSize(info->fileSize)};
    if (!info->volumeLabel.isEmpty()) {
        facts << info->volumeLabel;
    }
    if (info->compressed) {
        facts << tr("compressed");
    }
    if (info->uefi) {
        facts << "UEFI";
    }
    if (info->legacyBoot) {
        facts << "BIOS";
    }
    facts.removeAll(QString());
    auto text = facts.join(" · ");
    if (!info->canCopyBytes() && !info->canExtract()) {
        text += "\n" + tr("This file is not a system that can start.");
    } else if (!info->canCopyBytes()) {
        text += "\n" + tr("A byte copy of this image would not start: only the live drive is possible.");
    }
    m_information->setText(text);
    m_copy->setChecked(info->canCopyBytes());
    m_live->setChecked(!info->canCopyBytes() && info->canExtract());
    updateOptions();
}

void BootPage::updateOptions()
{
    const bool ready = m_image.has_value();
    m_copy->setEnabled(ready && m_image->canCopyBytes());
    m_live->setEnabled(ready && m_image->canExtract());
    const bool live = m_live->isChecked() && m_live->isEnabled();
    m_liveOptions->setEnabled(live);
    m_liveOptions->setVisible(live);
    m_verify->setEnabled(m_copy->isEnabled() && m_copy->isChecked());
    const bool persistent = ready && m_image->supportsPersistence();
    m_persistence->setEnabled(persistent);
    m_persistence->setToolTip(persistent ? QString()
                                         : tr("Only the live systems based on Debian and Ubuntu support it."));
    const bool enabled = persistent && m_persistence->isChecked();
    m_persistenceSize->setEnabled(enabled);
    // Ubuntu cannot open an encrypted persistent partition.
    m_encryption->setEnabled(enabled && m_image->family == ImageInfo::Family::Debian);
    m_create->setEnabled((live || (m_copy->isChecked() && m_copy->isEnabled())) && m_drives->drive().has_value());
}

void BootPage::create()
{
    const auto drive = m_drives->drive();
    if (!drive || !m_image) {
        return;
    }
    const auto checksum = m_checksum->text().trimmed().toLower();
    StorageOperation operation = WriteImageRequest{m_image->path, checksum, m_verify->isChecked()};
    if (m_live->isChecked()) {
        LiveUsbRequest request;
        request.image = m_image->path;
        request.sha256 = checksum;
        request.label = m_label->text().trimmed();
        request.legacyBoot = m_bios->isChecked();
        request.dataPartition = m_data->isChecked();
        if (m_persistence->isChecked() && m_persistence->isEnabled()) {
            request.persistenceSize = static_cast<quint64>(m_persistenceSize->value()) * GiB;
            request.persistenceLabel = m_image->persistenceLabel();
            if (m_encryption->isEnabled()) {
                const auto encryption = m_encryption->options();
                if (!encryption) {
                    showError(this, encryption.error());
                    return;
                }
                request.persistenceEncryption = *encryption;
            }
        }
        operation = request;
    }
    OperationDialog(m_model, *drive, operation, this).exec();
}

} // namespace usk
