/// @file OperationDialog.h
/// Preview, confirmation and progress of an operation on a drive.
#pragma once

#include "core/storage/HelperClient.h"
#include "core/storage/StorageRequest.h"
#include "gui/AppModel.h"

#include <QDialog>
#include <QElapsedTimer>

class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;

namespace usk {

/// The only way from the interface to a modification of a drive.
///
/// It shows the drive and every step. A destructive operation needs the name of the drive to be
/// typed, then the helper asks for the password through polkit.
class OperationDialog final : public QDialog
{
    Q_OBJECT

public:
    OperationDialog(AppModel& model, const Drive& drive, StorageOperation operation, QWidget* parent = nullptr);

    [[nodiscard]] bool succeeded() const { return m_succeeded; }
    [[nodiscard]] const QJsonObject& report() const { return m_result; }

    void reject() override;

private:
    void start();
    void finish(const QString& text, bool success);
    void updateStart();
    [[nodiscard]] static QString describe(const QJsonObject& data);

    AppModel& m_model;
    StorageRequest m_request;
    HelperClient m_client;
    bool m_allowed{true};
    bool m_succeeded{false};
    QJsonObject m_result;
    QElapsedTimer m_elapsed;

    QListWidget* m_steps;
    QLineEdit* m_confirmation{nullptr};
    QWidget* m_confirmationArea{nullptr};
    QProgressBar* m_progress;
    QLabel* m_status;
    QPlainTextEdit* m_details;
    QPushButton* m_save;
    QPushButton* m_start;
    QPushButton* m_close;
};

} // namespace usk
