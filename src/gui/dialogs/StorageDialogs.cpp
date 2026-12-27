#include "gui/dialogs/StorageDialogs.h"

#include "core/common/Units.h"
#include "gui/Theme.h"
#include "gui/widgets/PartitionEditor.h"
#include "gui/widgets/Widgets.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QTreeWidget>

#include <numeric>

namespace usk {
namespace {

QLineEdit* passwordField(const char* name)
{
    auto* field = new QLineEdit;
    field->setObjectName(name);
    field->setEchoMode(QLineEdit::Password);
    return field;
}

} // namespace

FormDialog::FormDialog(const QString& title, const QString& action, QWidget* parent) : QDialog(parent)
{
    setWindowTitle(title);
    resize(560, 520);
    auto* layout = new QVBoxLayout(this);
    auto* area = new QScrollArea;
    area->setWidgetResizable(true);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* content = new QWidget;
    content->setObjectName("pageContent");
    m_body = new QVBoxLayout(content);
    m_body->setContentsMargins(4, 4, 12, 4);
    area->setWidget(content);
    layout->addWidget(area, 1);
    auto* message = textLabel({});
    message->setObjectName("errorText");
    message->hide();
    layout->addWidget(message);
    auto* cancel = new QPushButton(tr("Cancel"));
    auto* next = primaryButton(action);
    next->setObjectName("next");
    next->setDefault(true);
    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    buttons->addWidget(cancel);
    buttons->addWidget(next);
    layout->addLayout(buttons);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(next, &QPushButton::clicked, this, [this, message] {
        if (const auto status = validate(); !status) {
            message->setText(status.error().localized());
            message->show();
        } else {
            accept();
        }
    });
}

PartitionDialog::PartitionDialog(const QString& title, quint64 maximumSize, QWidget* parent)
    : FormDialog(title, tr("Continue…"), parent), m_editor(new PartitionEditor(maximumSize))
{
    body()->addWidget(m_editor);
}

Status PartitionDialog::validate()
{
    auto specification = m_editor->specification();
    if (!specification) {
        return std::unexpected(specification.error());
    }
    m_specification = std::move(*specification);
    return {};
}

LayoutDialog::LayoutDialog(const Drive& drive, QWidget* parent)
    : FormDialog(tr("Format the drive"), tr("Continue…"), parent), m_size(drive.disk.size)
{
    resize(620, 640);
    auto* form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    m_table = new CalmComboBox;
    m_table->setObjectName("table");
    m_table->addItem(tr("GPT (recommended)"), static_cast<int>(PartitionTable::Gpt));
    m_table->addItem(tr("MBR (old computers, televisions, car radios)"), static_cast<int>(PartitionTable::Mbr));
    m_table->addItem(tr("No table: the file system uses the whole drive"), static_cast<int>(PartitionTable::None));
    m_erase = new CalmComboBox;
    m_erase->setObjectName("erase");
    m_erase->addItem(tr("Quick: the previous data can be recovered"), static_cast<int>(EraseMethod::Quick));
    m_erase->addItem(tr("Discard: tell the drive that its content is not used"),
                     static_cast<int>(EraseMethod::Discard));
    m_erase->addItem(tr("Overwrite with zeros"), static_cast<int>(EraseMethod::Zero));
    m_erase->addItem(tr("Overwrite with random data (before an encryption)"), static_cast<int>(EraseMethod::Random));
    form->addRow(tr("Partition table"), m_table);
    form->addRow(tr("Previous data"), m_erase);
    body()->addLayout(form);

    m_multiple = new QCheckBox(tr("Create several partitions"));
    m_multiple->setObjectName("multiple");
    body()->addWidget(m_multiple);
    m_single = new PartitionEditor(0);
    body()->addWidget(m_single);

    m_several = new QWidget;
    auto* several = new QVBoxLayout(m_several);
    several->setContentsMargins(0, 0, 0, 0);
    auto* preset = new CalmComboBox;
    preset->setObjectName("preset");
    preset->addItems({tr("Choose a template…"), tr("Public files and encrypted files"),
                      tr("Files for every system and Linux files")});
    several->addWidget(preset);
    m_list = new QTreeWidget;
    m_list->setObjectName("partitions");
    m_list->setRootIsDecorated(false);
    m_list->setHeaderLabels({tr("Size"), tr("File system"), tr("Name"), tr("Protection")});
    m_list->setMinimumHeight(150);
    several->addWidget(m_list);
    auto* add = new QPushButton(tr("Add a partition…"));
    add->setObjectName("addPartition");
    auto* remove = new QPushButton(tr("Remove"));
    several->addWidget(buttonRow({add, remove}));
    m_several->hide();
    body()->addWidget(m_several);
    body()->addStretch();

    connect(m_multiple, &QCheckBox::toggled, this, [this](bool on) {
        m_single->setVisible(!on);
        m_several->setVisible(on);
    });
    connect(preset, &QComboBox::activated, this, &LayoutDialog::applyPreset);
    connect(add, &QPushButton::clicked, this, [this] {
        PartitionDialog dialog(tr("New partition"), m_size, this);
        if (dialog.exec() == Accepted) {
            m_request.partitions << dialog.specification();
            showPartitions();
        }
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        const int row = m_list->indexOfTopLevelItem(m_list->currentItem());
        if (row >= 0) {
            m_request.partitions.removeAt(row);
            showPartitions();
        }
    });
}

void LayoutDialog::applyPreset(int index)
{
    if (index == 0) {
        return;
    }
    m_request.partitions.clear();
    PartitionSpec first;
    first.size = m_size / 2 / MiB * MiB;
    first.label = index == 1 ? "PUBLIC" : "FILES";
    PartitionSpec second;
    second.filesystem = "ext4";
    second.label = index == 1 ? "private" : "linux";
    m_request.partitions << first;
    if (index == 1) { // The passphrase is still needed.
        PartitionDialog dialog(tr("Encrypted partition"), m_size, this);
        dialog.findChild<EncryptionEditor*>()->setKind(EncryptionOptions::Kind::Luks2);
        if (dialog.exec() == Accepted) {
            m_request.partitions << dialog.specification();
        }
    } else {
        m_request.partitions << second;
    }
    showPartitions();
}

void LayoutDialog::showPartitions()
{
    m_list->clear();
    for (const auto& partition : std::as_const(m_request.partitions)) {
        const auto* filesystem = FilesystemCatalog::find(partition.filesystem);
        using Kind = EncryptionOptions::Kind;
        const auto kind = partition.encryption.kind;
        new QTreeWidgetItem(m_list, {partition.size == 0 ? tr("the rest") : formatSize(partition.size),
                                     filesystem != nullptr ? filesystem->name : partition.filesystem, partition.label,
                                     kind == Kind::None        ? tr("none")
                                     : kind == Kind::VeraCrypt ? "VeraCrypt"
                                     : kind == Kind::Luks1     ? "LUKS1"
                                                               : "LUKS2"});
    }
}

Status LayoutDialog::validate()
{
    m_request.table = static_cast<PartitionTable>(m_table->currentData().toInt());
    m_request.erase = static_cast<EraseMethod>(m_erase->currentData().toInt());
    if (!m_multiple->isChecked()) {
        const auto specification = m_single->specification();
        if (!specification) {
            return std::unexpected(specification.error());
        }
        m_request.partitions = {*specification};
    }
    // The other rules are verified here too, so the user can correct the form.
    return StorageRequest{{"/dev/sdx", {}, {}, {}, m_size}, m_request}.validate();
}

EraseDialog::EraseDialog(QWidget* parent) : FormDialog(tr("Erase the drive"), tr("Continue…"), parent)
{
    body()->addWidget(linkLabel(tr("<p><b>Encryption protects better than erasure on flash memory.</b> A USB drive "
                                   "keeps copies of the data in spare blocks that no program can reach. The "
                                   "<a href=\"https://ssd.eff.org\">Electronic Frontier Foundation</a> recommends "
                                   "encrypting the drive before the first use: forgetting the passphrase is then the "
                                   "best erasure.</p>")));
    m_profile = new CalmComboBox;
    m_profile->setObjectName("profile");
    m_profile->addItem(tr("Clear: zeros, 1 pass (NIST SP 800-88)"), static_cast<int>(EraseProfile::Clear));
    m_profile->addItem(tr("Random data, 1 pass"), static_cast<int>(EraseProfile::Random));
    m_profile->addItem(tr("Maximum for flash memory: 2 random passes, then zeros"),
                       static_cast<int>(EraseProfile::Maximum));
    m_profile->addItem(tr("DoD 5220.22-M, 3 passes"), static_cast<int>(EraseProfile::Dod));
    m_profile->addItem(tr("VSITR, 7 passes"), static_cast<int>(EraseProfile::Vsitr));
    body()->addWidget(m_profile);
    auto* explanation = mutedLabel({});
    body()->addWidget(explanation);
    m_verify = new QCheckBox(tr("Read the drive after the last pass and verify every byte"));
    m_verify->setChecked(true);
    m_hardware = new QCheckBox(tr("First ask the drive to erase itself, with its spare blocks"));
    m_hardware->setObjectName("hardware");
    m_hardware->setChecked(true);
    body()->addWidget(m_verify);
    body()->addWidget(m_hardware);
    body()->addWidget(mutedLabel(tr("Many USB drives refuse this command. The report tells if it was accepted. The "
                                    "keys of the encrypted volumes are always destroyed first.")));
    body()->addWidget(mutedLabel(tr("For very sensitive data, destroy the drive physically.")));
    body()->addStretch();
    const auto explain = [this, explanation] {
        switch (static_cast<EraseProfile>(m_profile->currentData().toInt())) {
        case EraseProfile::Clear:
            explanation->setText(
                tr("No software can recover the overwritten data. Enough before giving or selling a drive."));
            break;
        case EraseProfile::Random:
            explanation->setText(
                tr("Also hides which parts of the drive were used. Recommended before an encryption."));
            break;
        case EraseProfile::Maximum:
            explanation->setText(
                tr("Two complete overwrites replace most of the spare blocks. The most effective choice "
                   "for a USB flash drive."));
            break;
        case EraseProfile::Dod:
        case EraseProfile::Vsitr:
            explanation->setText(tr("Only when a regulation requires it. These methods were designed for old hard "
                                    "disks, and they wear flash memory out."));
            break;
        }
    };
    connect(m_profile, &QComboBox::currentIndexChanged, this, explain);
    explain();
}

EraseRequest EraseDialog::request() const
{
    return {static_cast<EraseProfile>(m_profile->currentData().toInt()), m_verify->isChecked(),
            m_hardware->isChecked()};
}

PassphraseDialog::PassphraseDialog(int number, QWidget* parent) : FormDialog(tr("Passphrases"), tr("Continue…"), parent)
{
    m_request.number = number;
    resize(480, 340);
    auto* form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    m_action = new CalmComboBox;
    m_action->setObjectName("keyAction");
    m_action->addItem(tr("Add a passphrase"), static_cast<int>(LuksKeyRequest::Action::Add));
    m_action->addItem(tr("Change a passphrase"), static_cast<int>(LuksKeyRequest::Action::Change));
    m_action->addItem(tr("Remove a passphrase"), static_cast<int>(LuksKeyRequest::Action::Remove));
    m_current = passwordField("currentPassphrase");
    m_new = passwordField("newPassphrase");
    m_again = passwordField("newPassphraseAgain");
    form->addRow(tr("Action"), m_action);
    form->addRow(tr("Current passphrase"), m_current);
    form->addRow(tr("New passphrase"), m_new);
    form->addRow(tr("Again"), m_again);
    body()->addLayout(form);
    body()->addStretch();
    connect(m_action, &QComboBox::currentIndexChanged, this, [this] {
        const bool removal =
            static_cast<LuksKeyRequest::Action>(m_action->currentData().toInt()) == LuksKeyRequest::Action::Remove;
        m_new->setEnabled(!removal);
        m_again->setEnabled(!removal);
    });
}

Status PassphraseDialog::validate()
{
    m_request.action = static_cast<LuksKeyRequest::Action>(m_action->currentData().toInt());
    m_request.passphrase = Secret(m_current->text());
    if (m_request.action != LuksKeyRequest::Action::Remove) {
        if (m_new->text() != m_again->text()) {
            return fail(ErrorCode::InvalidArgument, USK_TEXT("The two passphrases are different."));
        }
        m_request.newPassphrase = Secret(m_new->text());
    }
    return StorageRequest{{"/dev/sdx", {}, {}, {}, 1}, m_request}.validate();
}

UnlockDialog::UnlockDialog(bool unknown, QWidget* parent)
    : FormDialog(tr("Unlock the volume"), tr("Unlock"), parent), m_passphrase(passwordField("unlockPassphrase"))
{
    resize(440, 240);
    if (unknown) {
        body()->addWidget(textLabel(tr("The content is not recognized. A VeraCrypt volume looks like random data: "
                                       "if it is one, enter its passphrase.")));
    }
    m_passphrase->setAccessibleName(tr("Passphrase"));
    m_passphrase->setPlaceholderText(tr("Passphrase"));
    body()->addWidget(m_passphrase);
    body()->addStretch();
}

Status UnlockDialog::validate()
{
    if (m_passphrase->text().isEmpty()) {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("Enter the passphrase."));
    }
    m_secret = Secret(m_passphrase->text());
    return {};
}

} // namespace usk
