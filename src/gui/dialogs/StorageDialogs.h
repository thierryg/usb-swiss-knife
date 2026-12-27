/// @file StorageDialogs.h
/// Forms that prepare an operation. None of them modifies a drive.
#pragma once

#include "core/storage/BlockTypes.h"
#include "core/storage/StorageRequest.h"

#include <QDialog>

#include <optional>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QTreeWidget;
class QVBoxLayout;

namespace usk {

class PartitionEditor;

/// Dialog with an area for the fields, a message and two buttons.
class FormDialog : public QDialog
{
    Q_OBJECT

public:
    FormDialog(const QString& title, const QString& action, QWidget* parent);

protected:
    [[nodiscard]] QVBoxLayout* body() const { return m_body; }
    /// Reads the fields. An error is displayed and keeps the dialog open.
    virtual Status validate() = 0;

private:
    QVBoxLayout* m_body;
};

/// One partition: creation or formatting.
class PartitionDialog final : public FormDialog
{
    Q_OBJECT

public:
    PartitionDialog(const QString& title, quint64 maximumSize, QWidget* parent);
    [[nodiscard]] const PartitionSpec& specification() const { return m_specification; }

private:
    Status validate() override;
    PartitionEditor* m_editor;
    PartitionSpec m_specification;
};

/// Complete layout of a drive.
class LayoutDialog final : public FormDialog
{
    Q_OBJECT

public:
    LayoutDialog(const Drive& drive, QWidget* parent);
    [[nodiscard]] const LayoutRequest& layoutRequest() const { return m_request; }

private:
    Status validate() override;
    void showPartitions();
    void applyPreset(int index);

    quint64 m_size;
    LayoutRequest m_request;
    QComboBox* m_table;
    QComboBox* m_erase;
    QTreeWidget* m_list;
    PartitionEditor* m_single;
    QWidget* m_several;
    QCheckBox* m_multiple;
};

/// Destruction of the data beyond recovery.
class EraseDialog final : public FormDialog
{
    Q_OBJECT

public:
    explicit EraseDialog(QWidget* parent);
    [[nodiscard]] EraseRequest request() const;

private:
    Status validate() override { return {}; }
    QComboBox* m_profile;
    QCheckBox* m_verify;
    QCheckBox* m_hardware;
};

/// Passphrases of a LUKS volume.
class PassphraseDialog final : public FormDialog
{
    Q_OBJECT

public:
    PassphraseDialog(int number, QWidget* parent);
    [[nodiscard]] const LuksKeyRequest& request() const { return m_request; }

private:
    Status validate() override;
    LuksKeyRequest m_request;
    QComboBox* m_action;
    QLineEdit* m_current;
    QLineEdit* m_new;
    QLineEdit* m_again;
};

/// Opening of an encrypted volume.
class UnlockDialog final : public FormDialog
{
    Q_OBJECT

public:
    /// @param unknown the format is not recognized: VeraCrypt volumes look like random data.
    UnlockDialog(bool unknown, QWidget* parent);
    [[nodiscard]] const Secret& passphrase() const { return m_secret; }

private:
    Status validate() override;
    QLineEdit* m_passphrase;
    Secret m_secret;
};

} // namespace usk
