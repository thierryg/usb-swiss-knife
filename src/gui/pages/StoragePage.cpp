#include "gui/pages/StoragePage.h"

#include "core/common/Units.h"
#include "core/storage/SafetyGuard.h"
#include "core/storage/VolumeManager.h"
#include "gui/Async.h"
#include "gui/FileManagers.h"
#include "gui/Theme.h"
#include "gui/dialogs/OperationDialog.h"
#include "gui/dialogs/StorageDialogs.h"
#include "gui/widgets/Charts.h"

#include <QFileDialog>
#include <QHeaderView>
#include <QMessageBox>
#include <QTreeWidget>

namespace usk {

DriveSelector::DriveSelector(AppModel& model, QWidget* parent) : CalmComboBox(parent), m_model(model)
{
    setObjectName("drives");
    setAccessibleName(tr("Drive"));
    connect(&model, &AppModel::changed, this, &DriveSelector::reload);
    connect(this, &QComboBox::currentIndexChanged, this, &DriveSelector::driveChanged);
    reload();
}

std::optional<Drive> DriveSelector::drive() const
{
    for (const auto& drive : m_model.drives()) {
        if (drive.disk.path == currentData().toString()) {
            return drive;
        }
    }
    return std::nullopt;
}

void DriveSelector::reload()
{
    const auto selected = currentData().toString();
    {
        const QSignalBlocker blocker(this);
        clear();
        for (const auto& drive : m_model.drives()) {
            addItem(QString("%1 · %2 · %3").arg(drive.displayName(), formatSize(drive.disk.size), drive.disk.path),
                    drive.disk.path);
        }
        setCurrentIndex(std::max(0, findData(selected)));
        setEnabled(count() > 0);
        if (count() == 0) {
            addItem(tr("No USB drive is connected"), QString());
        }
    }
    emit driveChanged();
}

StoragePage::StoragePage(AppModel& model, QWidget* parent)
    : ScrollPage(tr("USB drives"), tr("Partitions, formatting, encryption, erasure and tests."), parent), m_model(model)
{
    auto* row = new QHBoxLayout;
    m_drives = new DriveSelector(model);
    row->addWidget(m_drives, 1);
    auto* refresh = iconButton("refresh", {}, tr("Refresh"));
    auto* ejection = iconButton("eject", tr("Eject"), tr("Unmount the drive and turn off its port"));
    row->addWidget(refresh);
    row->addWidget(ejection);
    body()->addLayout(row);
    m_content = new QWidget;
    auto* content = new QVBoxLayout(m_content);
    content->setContentsMargins(0, 0, 0, 0);
    content->setSpacing(12);
    content->addWidget(createVolumes());
    content->addWidget(createActions());
    body()->addWidget(m_content);

    auto* tools =
        new Card(tr("Other tools"), tr("These programs modify drives without the protections of this window."));
    auto* gparted = new QPushButton("GParted");
    gparted->setObjectName("gparted");
    auto* disks = new QPushButton(tr("Disks (GNOME)"));
    disks->setObjectName("disks");
    tools->body()->addWidget(buttonRow({gparted, disks}));
    body()->addWidget(tools);
    body()->addStretch();

    connect(refresh, &QToolButton::clicked, &model, &AppModel::refresh);
    connect(ejection, &QToolButton::clicked, this, &StoragePage::eject);
    connect(gparted, &QPushButton::clicked, this, [this] { launch("gparted"); });
    connect(disks, &QPushButton::clicked, this, [this] { launch("gnome-disks"); });
    connect(m_drives, &DriveSelector::driveChanged, this, &StoragePage::showDrive);
    showDrive();
}

QWidget* StoragePage::createVolumes()
{
    auto* card = new Card(tr("Volumes"));
    m_summary = mutedLabel({});
    card->body()->addWidget(m_summary);
    m_map = new DriveMap;
    card->body()->addWidget(m_map);
    m_volumes = new QTreeWidget;
    m_volumes->setObjectName("volumes");
    m_volumes->setHeaderLabels({tr("Volume"), tr("Name"), tr("Content"), tr("Size"), tr("Mounted on")});
    m_volumes->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_volumes->setMinimumHeight(170);
    m_volumes->setAccessibleName(tr("Volumes"));
    card->body()->addWidget(m_volumes);
    const auto button = [](const QString& text, const char* name) {
        auto* result = new QPushButton(text);
        result->setObjectName(name);
        return result;
    };
    m_mount = button(tr("Mount"), "mount");
    m_open = button(tr("Open in the file manager"), "openVolume");
    m_open->setToolTip(tr("Mounts the volume first when necessary. The program is selected in the settings."));
    m_unlock = button(tr("Unlock…"), "unlock");
    m_format = button(tr("Format this partition…"), "formatPartition");
    m_add = button(tr("Add a partition…"), "add");
    m_delete = button(tr("Delete this partition…"), "delete");
    m_passphrases = button(tr("Passphrases…"), "passphrases");
    m_wipe = button(tr("Overwrite the free space…"), "wipeFree");
    m_wipe->setToolTip(tr("The files that are already deleted will no longer be recoverable. The other files stay."));
    card->body()->addWidget(buttonRow({m_mount, m_open, m_unlock, m_format, m_add, m_delete, m_passphrases, m_wipe}));

    connect(m_volumes, &QTreeWidget::currentItemChanged, this, &StoragePage::updateActions);
    connect(m_mount, &QPushButton::clicked, this, &StoragePage::mountOrUnmount);
    connect(m_open, &QPushButton::clicked, this, &StoragePage::openVolume);
    connect(m_unlock, &QPushButton::clicked, this, &StoragePage::unlockOrLock);
    connect(m_passphrases, &QPushButton::clicked, this, &StoragePage::editPassphrases);
    connect(m_format, &QPushButton::clicked, this, [this] {
        PartitionDialog dialog(tr("Format this partition"), 0, this);
        if (dialog.exec() == QDialog::Accepted) {
            execute(FormatPartitionRequest{volume()->number, dialog.specification()});
        }
    });
    connect(m_add, &QPushButton::clicked, this, [this] {
        const auto drive = m_drives->drive();
        PartitionDialog dialog(tr("New partition"), drive ? drive->disk.size : 0, this);
        if (dialog.exec() == QDialog::Accepted) {
            execute(AddPartitionRequest{dialog.specification()});
        }
    });
    connect(m_delete, &QPushButton::clicked, this, [this] { execute(DeletePartitionRequest{volume()->number}); });
    connect(m_wipe, &QPushButton::clicked, this, [this] { execute(WipeFreeSpaceRequest{volume()->number}); });
    return card;
}

QWidget* StoragePage::createActions()
{
    auto* card = new Card(tr("Whole drive"));
    auto* format = primaryButton(tr("Format…"));
    format->setObjectName("formatDrive");
    auto* erase = new QPushButton(tr("Erase beyond recovery…"));
    erase->setObjectName("eraseDrive");
    auto* image = new QPushButton(tr("Copy to an image…"));
    auto* capacity = new QPushButton(tr("Test the real capacity…"));
    capacity->setToolTip(tr("Detects the counterfeit drives. The data is lost."));
    auto* speed = new QPushButton(tr("Measure the speed"));
    speed->setObjectName("benchmark");
    card->body()->addWidget(buttonRow({format, erase, image, capacity, speed}));
    card->body()->addWidget(new Badge("lock",
                                      tr("Encrypt a drive before its first use: it is safer than erasing it later."),
                                      Theme::colors().accent));
    connect(format, &QPushButton::clicked, this, [this] {
        if (const auto drive = m_drives->drive()) {
            LayoutDialog dialog(*drive, this);
            if (dialog.exec() == QDialog::Accepted) {
                execute(dialog.layoutRequest());
            }
        }
    });
    connect(erase, &QPushButton::clicked, this, [this] {
        EraseDialog dialog(this);
        if (dialog.exec() == QDialog::Accepted) {
            execute(dialog.request());
        }
    });
    connect(image, &QPushButton::clicked, this, &StoragePage::acquire);
    connect(capacity, &QPushButton::clicked, this, [this] { execute(CapacityTestRequest{}); });
    connect(speed, &QPushButton::clicked, this, [this] { execute(BenchmarkRequest{}); });
    return card;
}

void StoragePage::showDrive()
{
    const auto drive = m_drives->drive();
    m_content->setEnabled(drive.has_value());
    const auto selected = volume();
    m_volumes->clear();
    if (!drive) {
        m_map->setDrive({});
        m_summary->setText(tr("Connect a USB drive."));
        updateActions();
        return;
    }
    m_map->setDrive(*drive);
    QStringList details{drive->disk.path, formatSize(drive->disk.size), tr("USB port %1").arg(drive->identity.usbId),
                        drive->partitionTable.isEmpty() ? tr("no partition table") : drive->partitionTable.toUpper()};
    if (drive->disk.readOnly) {
        details << tr("read-only");
    }
    m_summary->setText(details.join(" · "));
    QTreeWidgetItem* current = nullptr;
    const std::function<void(const Volume&, QTreeWidgetItem*)> add = [&](const Volume& item, QTreeWidgetItem* parent) {
        const auto* filesystem = FilesystemCatalog::find(item.filesystem);
        const auto content = item.filesystem.isEmpty()
                                 ? (item.children.isEmpty() ? tr("not recognized") : tr("partitions"))
                             : item.filesystem == "crypto_LUKS" ? tr("LUKS encryption")
                             : filesystem != nullptr            ? filesystem->name
                                                                : item.filesystem;
        const QStringList texts{item.path, item.label, content, formatSize(item.size), item.mountPoints.join(", ")};
        auto* row = parent != nullptr ? new QTreeWidgetItem(parent, texts) : new QTreeWidgetItem(m_volumes, texts);
        row->setIcon(0, Theme::icon(item.isEncrypted() ? "lock" : "storage"));
        row->setData(0, Qt::UserRole, item.path);
        if (selected && selected->path == item.path) {
            current = row;
        }
        for (const auto& child : item.children) {
            add(child, row);
        }
    };
    add(drive->disk, nullptr);
    m_volumes->expandAll();
    auto* first = m_volumes->topLevelItem(0);
    m_volumes->setCurrentItem(current != nullptr ? current : first->childCount() > 0 ? first->child(0) : first);
    updateActions();
}

std::optional<Volume> StoragePage::volume() const
{
    const auto drive = m_drives->drive();
    const auto* item = m_volumes->currentItem();
    if (!drive || item == nullptr) {
        return std::nullopt;
    }
    for (const auto& volume : drive->allVolumes()) {
        if (volume.path == item->data(0, Qt::UserRole).toString()) {
            return volume;
        }
    }
    return std::nullopt;
}

void StoragePage::updateActions()
{
    const auto drive = m_drives->drive();
    const auto current = volume();
    const bool partition = current && current->type == "part";
    const bool leaf = current && current->children.isEmpty();
    const bool readable = leaf && !current->filesystem.isEmpty() && !current->isEncrypted();
    m_mount->setEnabled(readable);
    m_open->setEnabled(readable);
    m_mount->setText(current && current->isMounted() ? tr("Unmount") : tr("Mount"));
    const bool opened =
        current && std::ranges::any_of(current->children, [](const Volume& child) { return child.type == "crypt"; });
    // An unknown content can be a VeraCrypt volume.
    m_unlock->setEnabled(current && (current->isEncrypted() || opened ||
                                     (leaf && current->filesystem.isEmpty() && current->type != "crypt")));
    m_unlock->setText(opened ? tr("Lock") : tr("Unlock…"));
    m_format->setEnabled(partition);
    m_delete->setEnabled(partition);
    m_add->setEnabled(drive && !drive->partitionTable.isEmpty());
    m_passphrases->setEnabled(current && current->filesystem == "crypto_LUKS");
    m_wipe->setEnabled(readable && current->type != "crypt" && current->filesystem != "iso9660");
}

void StoragePage::execute(const StorageOperation& operation)
{
    if (const auto drive = m_drives->drive()) {
        OperationDialog(m_model, *drive, operation, this).exec();
    }
}

void StoragePage::mountOrUnmount()
{
    const auto current = volume();
    if (!current) {
        return;
    }
    runAsync(
        this,
        [path = current->path, mounted = current->isMounted()]() -> Status {
            if (mounted) {
                return VolumeManager::unmount(path);
            }
            const auto point = VolumeManager::mount(path);
            return point ? Status{} : std::unexpected(point.error());
        },
        [this](const Status& status) {
            if (!status) {
                showError(this, status.error());
            }
            m_model.refresh();
        });
}

void StoragePage::openVolume()
{
    const auto current = volume();
    if (!current) {
        return;
    }
    const auto open = [this](const QString& directory) {
        if (const auto status = FileManagers::open(m_model.services(), directory); !status) {
            showError(this, status.error());
        }
    };
    if (current->isMounted()) {
        open(current->mountPoints.first());
        return;
    }
    runAsync(
        this, [path = current->path] { return VolumeManager::mount(path); },
        [this, open](const Result<QString>& point) {
            m_model.refresh();
            if (point) {
                open(*point);
            } else {
                showError(this, point.error());
            }
        });
}

void StoragePage::unlockOrLock()
{
    const auto current = volume();
    if (!current) {
        return;
    }
    const auto done = [this](const Status& status) {
        if (!status) {
            showError(this, status.error());
        }
        m_model.refresh();
    };
    if (!current->children.isEmpty()) {
        runAsync(
            this, [path = current->path] { return VolumeManager::lock(path); }, done);
        return;
    }
    UnlockDialog dialog(current->filesystem.isEmpty(), this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    if (current->filesystem.isEmpty()) { // UDisks2 does not recognize VeraCrypt volumes.
        execute(UnlockRequest{current->number, EncryptionOptions::Kind::VeraCrypt, dialog.passphrase()});
        return;
    }
    runAsync(
        this,
        [path = current->path, secret = dialog.passphrase()]() -> Status {
            const auto opened = VolumeManager::unlock(path, secret);
            return opened ? Status{} : std::unexpected(opened.error());
        },
        done);
}

void StoragePage::editPassphrases()
{
    const auto current = volume();
    if (!current) {
        return;
    }
    PassphraseDialog dialog(current->number, this);
    if (dialog.exec() == QDialog::Accepted) {
        execute(dialog.request());
    }
}

void StoragePage::acquire()
{
    const auto path = QFileDialog::getSaveFileName(this, tr("Copy the drive to an image"), "usb-drive.img",
                                                   tr("Disk images (*.img *.dd *.raw)"));
    if (!path.isEmpty()) {
        execute(AcquireRequest{path});
    }
}

void StoragePage::eject()
{
    const auto drive = m_drives->drive();
    if (!drive) {
        return;
    }
    runAsync(
        this, [drive = *drive] { return VolumeManager::eject(drive); },
        [this](const Status& status) {
            if (!status) {
                showError(this, status.error());
            }
            m_model.refresh();
        });
}

void StoragePage::launch(const QString& program)
{
    const auto path = m_model.services().runner.findExecutable(program);
    if (path.isEmpty()) {
        showError(this, {ErrorCode::NotFound, {USK_TEXT("The program %1 is not installed."), {program}}});
        return;
    }
    const auto drive = m_drives->drive();
    QStringList arguments;
    if (drive) {
        arguments =
            program == "gnome-disks" ? QStringList{"--block-device", drive->disk.path} : QStringList{drive->disk.path};
    }
    if (!m_model.services().launch(path, arguments)) {
        showError(this, {ErrorCode::Process, {USK_TEXT("The program %1 could not be started."), {program}}});
    }
}

} // namespace usk
