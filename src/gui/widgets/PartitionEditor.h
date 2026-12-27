/// @file PartitionEditor.h
/// Fields that describe a partition and its encryption.
#pragma once

#include "core/storage/FilesystemCatalog.h"
#include "core/storage/StorageRequest.h"

#include <QMap>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QProgressBar;

namespace usk {

/// Choice of the encryption, with the passphrase and an optional recovery key.
class EncryptionEditor final : public QWidget
{
    Q_OBJECT

public:
    /// @param linuxOnly only offers LUKS, for the persistence of a live system.
    explicit EncryptionEditor(bool linuxOnly = false, QWidget* parent = nullptr);

    /// Verifies the two passphrases.
    [[nodiscard]] Result<EncryptionOptions> options() const;
    void setKind(EncryptionOptions::Kind kind);

signals:
    void changed();

private:
    void update();

    QComboBox* m_kind;
    QLabel* m_explanation;
    QWidget* m_fields;
    QComboBox* m_cipher;
    QLineEdit* m_passphrase;
    QLineEdit* m_again;
    QProgressBar* m_strength;
    QCheckBox* m_recovery;
    QLineEdit* m_recoveryKey;
};

/// File system, name, options, size and encryption.
class PartitionEditor final : public QWidget
{
    Q_OBJECT

public:
    /// @param maximumSize largest size that can be chosen, or zero to hide the size.
    explicit PartitionEditor(quint64 maximumSize, QWidget* parent = nullptr);

    [[nodiscard]] Result<PartitionSpec> specification() const;
    [[nodiscard]] EncryptionEditor* encryption() const { return m_encryption; }

private:
    void showFilesystem();

    quint64 m_maximum;
    QComboBox* m_filesystem;
    QLabel* m_summary;
    QLineEdit* m_label;
    QLineEdit* m_size{nullptr};
    QWidget* m_options;
    QFormLayout* m_optionLayout;
    QMap<QString, std::function<QString()>> m_values;
    EncryptionEditor* m_encryption;
};

} // namespace usk
