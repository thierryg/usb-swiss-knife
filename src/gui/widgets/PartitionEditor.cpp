#include "gui/widgets/PartitionEditor.h"

#include "core/common/Units.h"
#include "gui/widgets/Widgets.h"

#include <QCheckBox>
#include <QClipboard>
#include <QFormLayout>
#include <QGuiApplication>
#include <QLineEdit>
#include <QProgressBar>
#include <QSpinBox>

namespace usk {

using Kind = EncryptionOptions::Kind;

EncryptionEditor::EncryptionEditor(bool linuxOnly, QWidget* parent) : QWidget(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    m_kind = new CalmComboBox;
    m_kind->setObjectName("encryptionKind");
    m_kind->setAccessibleName(tr("Encryption"));
    m_kind->addItem(tr("No encryption"), static_cast<int>(Kind::None));
    m_kind->addItem(tr("LUKS2 (Linux, recommended)"), static_cast<int>(Kind::Luks2));
    if (!linuxOnly) {
        m_kind->addItem(tr("VeraCrypt (Linux, Windows and macOS)"), static_cast<int>(Kind::VeraCrypt));
        m_kind->addItem(tr("LUKS1 (old Linux systems)"), static_cast<int>(Kind::Luks1));
    }
    layout->addWidget(m_kind);
    m_explanation = mutedLabel({});
    layout->addWidget(m_explanation);

    m_fields = new QWidget;
    auto* form = new QFormLayout(m_fields);
    form->setContentsMargins(0, 0, 0, 0);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    m_passphrase = new QLineEdit;
    m_passphrase->setObjectName("passphrase");
    m_passphrase->setEchoMode(QLineEdit::Password);
    m_again = new QLineEdit;
    m_again->setObjectName("passphraseAgain");
    m_again->setEchoMode(QLineEdit::Password);
    m_strength = new QProgressBar;
    m_strength->setRange(0, 4);
    m_strength->setTextVisible(false);
    m_strength->setAccessibleName(tr("Strength of the passphrase"));
    m_cipher = new CalmComboBox;
    for (const auto& [text, value] :
         {std::pair{"AES-256 (XTS)", "aes-xts-plain64"}, std::pair{"Serpent-256 (XTS)", "serpent-xts-plain64"},
          std::pair{"Twofish-256 (XTS)", "twofish-xts-plain64"}}) {
        m_cipher->addItem(text, value);
    }
    m_recovery = new QCheckBox(tr("Add a recovery key, to print or to write down"));
    m_recovery->setObjectName("recovery");
    m_recoveryKey = new QLineEdit;
    m_recoveryKey->setObjectName("recoveryKey");
    m_recoveryKey->setReadOnly(true);
    m_recoveryKey->hide();
    form->addRow(tr("Passphrase"), m_passphrase);
    form->addRow(tr("Again"), m_again);
    form->addRow(tr("Strength"), m_strength);
    form->addRow(tr("Cipher"), m_cipher);
    form->addRow(m_recovery);
    form->addRow(m_recoveryKey);
    layout->addWidget(m_fields);

    connect(m_kind, &QComboBox::currentIndexChanged, this, &EncryptionEditor::update);
    connect(m_passphrase, &QLineEdit::textChanged, this, [this](const QString& text) {
        const auto strength = estimateStrength(text);
        m_strength->setValue(strength.score);
        m_strength->setToolTip(tr("About %1 bits").arg(static_cast<int>(strength.bits)));
        emit changed();
    });
    connect(m_again, &QLineEdit::textChanged, this, &EncryptionEditor::changed);
    connect(m_recovery, &QCheckBox::toggled, this, [this](bool on) {
        m_recoveryKey->setText(on ? generateRecoveryKey() : QString());
        m_recoveryKey->setVisible(on);
    });
    update();
}

void EncryptionEditor::setKind(Kind kind)
{
    m_kind->setCurrentIndex(m_kind->findData(static_cast<int>(kind)));
}

void EncryptionEditor::update()
{
    const auto kind = static_cast<Kind>(m_kind->currentData().toInt());
    m_fields->setVisible(kind != Kind::None);
    m_explanation->setText(
        kind == Kind::None        ? tr("Everyone who finds the drive can read it.")
        : kind == Kind::VeraCrypt ? tr("Windows and macOS need the program VeraCrypt to open the drive.")
        : kind == Kind::Luks1     ? tr("Only for systems without LUKS2. The protection against guessing is weaker.")
                                  : tr("Built into Linux. Windows and macOS cannot open the drive."));
    m_cipher->setEnabled(kind != Kind::VeraCrypt);
    if (kind == Kind::VeraCrypt) {
        m_cipher->setCurrentIndex(0);
        m_recovery->setChecked(false); // This format has a single passphrase.
    }
    m_recovery->setEnabled(kind != Kind::VeraCrypt);
    emit changed();
}

Result<EncryptionOptions> EncryptionEditor::options() const
{
    EncryptionOptions options;
    options.kind = static_cast<Kind>(m_kind->currentData().toInt());
    if (!options.isEnabled()) {
        return options;
    }
    if (m_passphrase->text() != m_again->text()) {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("The two passphrases are different."));
    }
    options.cipher = m_cipher->currentData().toString();
    options.passphrase = Secret(m_passphrase->text());
    if (m_recovery->isChecked()) {
        options.recoveryKey = Secret(m_recoveryKey->text());
    }
    return options;
}

PartitionEditor::PartitionEditor(quint64 maximumSize, QWidget* parent) : QWidget(parent), m_maximum(maximumSize)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    m_filesystem = new CalmComboBox;
    m_filesystem->setObjectName("filesystem");
    for (const auto& filesystem : FilesystemCatalog::all()) {
        m_filesystem->addItem(filesystem.name, filesystem.id);
    }
    m_filesystem->setCurrentIndex(m_filesystem->findData("exfat"));
    form->addRow(tr("File system"), m_filesystem);
    m_summary = mutedLabel({});
    form->addRow(m_summary);
    m_label = new QLineEdit;
    m_label->setObjectName("label");
    form->addRow(tr("Name"), m_label);
    if (maximumSize != 0) {
        m_size = new QLineEdit;
        m_size->setObjectName("size");
        m_size->setPlaceholderText(tr("All the free space, or a size such as 4 GB"));
        form->addRow(tr("Size"), m_size);
    }
    layout->addLayout(form);

    auto* encryption = new Card(tr("Protection"));
    m_encryption = new EncryptionEditor;
    encryption->body()->addWidget(m_encryption);
    layout->addWidget(encryption);

    auto* advanced = new QCheckBox(tr("Show the advanced options"));
    advanced->setObjectName("advanced");
    layout->addWidget(advanced);
    m_options = new QWidget;
    m_optionLayout = new QFormLayout(m_options);
    m_optionLayout->setContentsMargins(0, 0, 0, 0);
    m_optionLayout->setRowWrapPolicy(QFormLayout::WrapLongRows);
    m_options->hide();
    layout->addWidget(m_options);
    layout->addStretch();
    connect(advanced, &QCheckBox::toggled, m_options, &QWidget::setVisible);
    connect(m_filesystem, &QComboBox::currentIndexChanged, this, &PartitionEditor::showFilesystem);
    showFilesystem();
}

void PartitionEditor::showFilesystem()
{
    const auto* filesystem = FilesystemCatalog::find(m_filesystem->currentData().toString());
    if (filesystem == nullptr) {
        return;
    }
    m_summary->setText(filesystem->summary.localized());
    m_label->setPlaceholderText(tr("Up to %1 characters").arg(filesystem->labelLength));
    m_values.clear();
    while (m_optionLayout->rowCount() > 0) {
        m_optionLayout->removeRow(0);
    }
    for (const auto& option : filesystem->options) {
        QWidget* field = nullptr;
        switch (option.kind) {
        case FormatOption::Kind::Choice: {
            auto* box = new CalmComboBox;
            for (const auto& choice : option.choices) {
                box->addItem(choice.value.isEmpty()  ? tr("Automatic")
                             : choice.text.isEmpty() ? choice.value
                                                     : Message(choice.text).localized(),
                             choice.value);
            }
            box->setCurrentIndex(std::max(0, box->findData(option.defaultValue)));
            m_values[option.id] = [box] { return box->currentData().toString(); };
            field = box;
            break;
        }
        case FormatOption::Kind::Switch: {
            auto* box = new QCheckBox;
            box->setChecked(option.defaultValue == "yes");
            m_values[option.id] = [box] { return QString(box->isChecked() ? "yes" : "no"); };
            field = box;
            break;
        }
        case FormatOption::Kind::Number: {
            auto* box = new QSpinBox;
            box->setRange(option.minimum, option.maximum);
            box->setValue(option.defaultValue.toInt());
            m_values[option.id] = [box] { return QString::number(box->value()); };
            field = box;
            break;
        }
        case FormatOption::Kind::Hexadecimal: {
            auto* line = new QLineEdit(option.defaultValue);
            line->setPlaceholderText(tr("Automatic"));
            m_values[option.id] = [line] { return line->text().trimmed(); };
            field = line;
            break;
        }
        }
        field->setObjectName("option-" + option.id);
        m_optionLayout->addRow(option.title.localized(), field);
    }
}

Result<PartitionSpec> PartitionEditor::specification() const
{
    PartitionSpec spec;
    spec.filesystem = m_filesystem->currentData().toString();
    const auto& filesystem = *FilesystemCatalog::find(spec.filesystem);
    spec.label = m_label->text().trimmed();
    if (m_size != nullptr && !m_size->text().trimmed().isEmpty()) {
        const auto size = parseSize(m_size->text());
        if (!size || *size > m_maximum) {
            return fail(ErrorCode::InvalidArgument, USK_TEXT("The size is not valid."));
        }
        spec.size = *size;
    }
    for (auto it = m_values.cbegin(); it != m_values.cend(); ++it) {
        if (const auto value = it.value()(); !value.isEmpty()) {
            spec.options[it.key()] = value;
        }
    }
    auto encryption = m_encryption->options();
    if (!encryption) {
        return std::unexpected(encryption.error());
    }
    spec.encryption = std::move(*encryption);
    USK_TRY(FilesystemCatalog::validate(filesystem, spec.label, spec.options, spec.size));
    return spec;
}

} // namespace usk
