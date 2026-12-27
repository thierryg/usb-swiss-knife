#include "gui/dialogs/OperationDialog.h"

#include "core/common/FileSystem.h"
#include "core/common/Units.h"
#include "core/storage/Plan.h"
#include "core/storage/SafetyGuard.h"
#include "gui/Theme.h"
#include "gui/widgets/Widgets.h"

#include <QFileDialog>
#include <QJsonDocument>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QProgressBar>

namespace usk {

OperationDialog::OperationDialog(AppModel& model, const Drive& drive, StorageOperation operation, QWidget* parent)
    : QDialog(parent), m_model(model), m_request{drive.identity, std::move(operation)},
      m_client(model.services().runner)
{
    const bool destructive = m_request.isDestructive();
    setWindowTitle(destructive ? tr("Confirm the modification of the drive") : tr("Operation"));
    resize(640, 560);
    if (!model.services().helperCommand.isEmpty()) {
        m_client.setCommand(model.services().helperCommand);
    }
    auto* layout = new QVBoxLayout(this);
    layout->setSpacing(10);

    auto* card = new Card(drive.displayName());
    card->body()->addWidget(textLabel(tr("%1 · %2 · USB port %3 · serial number %4")
                                          .arg(drive.disk.path, formatSize(drive.disk.size), drive.identity.usbId,
                                               drive.identity.serial.isEmpty() ? "–" : drive.identity.serial)));
    layout->addWidget(card);
    m_steps = new QListWidget;
    m_steps->setObjectName("steps");
    m_steps->setWordWrap(true);
    m_steps->setSelectionMode(QAbstractItemView::NoSelection);
    m_steps->setAccessibleName(tr("Steps"));
    layout->addWidget(m_steps, 1);

    const auto plan = buildPlan(m_request, drive);
    if (plan) {
        for (const auto& step : plan->steps) {
            auto* item = new QListWidgetItem(step.title.localized(), m_steps);
            item->setToolTip(step.commandLine());
        }
        QStringList missing;
        for (const auto& program : requiredPrograms(*plan)) {
            if (model.services().runner.findExecutable(program).isEmpty()) {
                missing << program;
            }
        }
        if (!missing.isEmpty()) {
            layout->addWidget(new Badge("warning", tr("Programs that are not installed: %1").arg(missing.join(", ")),
                                        Theme::colors().error));
            m_allowed = false;
        }
    } else {
        layout->addWidget(textLabel(plan.error().localized()));
        m_allowed = false;
    }
    if (destructive) {
        for (const auto& blocker : SafetyGuard::blockers(drive)) {
            layout->addWidget(new Badge("warning", blocker.localized(), Theme::colors().error));
            m_allowed = false;
        }
    }
    if (destructive && m_allowed) {
        m_confirmationArea = new QWidget;
        auto* area = new QVBoxLayout(m_confirmationArea);
        area->setContentsMargins(0, 0, 0, 0);
        area->addWidget(
            new Badge("warning", tr("Data on this drive will be lost permanently."), Theme::colors().error));
        area->addWidget(textLabel(tr("Type %1 to confirm:").arg(drive.disk.path)));
        m_confirmation = new QLineEdit;
        m_confirmation->setObjectName("confirmation");
        m_confirmation->setAccessibleName(tr("Name of the drive"));
        area->addWidget(m_confirmation);
        layout->addWidget(m_confirmationArea);
        connect(m_confirmation, &QLineEdit::textChanged, this, &OperationDialog::updateStart);
    }

    m_progress = new QProgressBar;
    m_progress->setRange(0, 1000);
    m_progress->setTextVisible(false);
    m_progress->hide();
    layout->addWidget(m_progress);
    m_status = textLabel({});
    m_status->setObjectName("status");
    m_status->hide();
    layout->addWidget(m_status);
    m_details = new QPlainTextEdit;
    m_details->setObjectName("details");
    m_details->setReadOnly(true);
    m_details->setMaximumHeight(150);
    m_details->hide();
    layout->addWidget(m_details);

    auto* buttons = new QHBoxLayout;
    m_save = new QPushButton(tr("Save the report…"));
    m_save->setObjectName("saveReport");
    m_save->hide();
    connect(m_save, &QPushButton::clicked, this, [this] {
        const auto path = QFileDialog::getSaveFileName(this, tr("Save the report"), "usb-report.json", "JSON (*.json)");
        if (path.isEmpty()) {
            return;
        }
        if (const auto saved = writePrivateFile(path, QJsonDocument(m_result).toJson()); !saved) {
            showError(this, saved.error());
        }
    });
    buttons->addWidget(m_save);
    buttons->addStretch();
    m_close = new QPushButton(tr("Cancel"));
    m_close->setAutoDefault(false);
    m_start = primaryButton(tr("Start"));
    m_start->setObjectName("start");
    buttons->addWidget(m_close);
    buttons->addWidget(m_start);
    layout->addLayout(buttons);
    connect(m_close, &QPushButton::clicked, this, &OperationDialog::reject);
    connect(m_start, &QPushButton::clicked, this, &OperationDialog::start);

    connect(&m_client, &HelperClient::stepStarted, this, [this](int index) {
        for (int i = 0; i < m_steps->count(); ++i) {
            m_steps->item(i)->setIcon(i < index    ? Theme::icon("check", &Theme::Colors::success)
                                      : i == index ? Theme::icon("play", &Theme::Colors::accent)
                                                   : QIcon());
        }
        if (auto* item = m_steps->item(index)) {
            m_steps->scrollToItem(item);
            m_status->setText(item->text());
        }
    });
    connect(&m_client, &HelperClient::progressed, this, [this](double fraction, double speed) {
        m_progress->setValue(static_cast<int>(fraction * 1000));
        QStringList parts{QString("%1 %").arg(static_cast<int>(fraction * 100))};
        if (speed > 0) {
            parts << tr("%1 per second").arg(formatSize(static_cast<quint64>(speed)));
        }
        if (const auto seconds = m_elapsed.elapsed() / 1000; fraction > 0.02 && seconds > 5) {
            parts << tr("about %1 left")
                         .arg(formatDuration(
                             static_cast<qint64>(static_cast<double>(seconds) * (1 - fraction) / fraction)));
        }
        m_status->setText(parts.join(" · "));
    });
    connect(&m_client, &HelperClient::logged, this, [this](const Message& message) {
        m_details->show();
        m_details->appendPlainText(message.localized());
    });
    connect(&m_client, &HelperClient::succeeded, this, [this](const QJsonObject& result) {
        m_result = result;
        m_progress->setValue(1000);
        for (int i = 0; i < m_steps->count(); ++i) {
            m_steps->item(i)->setIcon(Theme::icon("check", &Theme::Colors::success));
        }
        if (const auto text = describe(result); !text.isEmpty()) {
            m_details->show();
            m_details->appendPlainText(text);
            m_save->show();
        }
        finish(tr("Finished successfully."), true);
    });
    connect(&m_client, &HelperClient::failed, this, [this](const Error& error) {
        if (!error.details.isEmpty()) {
            m_details->show();
            m_details->appendPlainText(error.details);
        }
        finish(error.message.localized(), false);
    });
    updateStart();
}

void OperationDialog::updateStart()
{
    m_start->setEnabled(m_allowed &&
                        (m_confirmation == nullptr || m_confirmation->text().trimmed() == m_request.device.node));
}

void OperationDialog::start()
{
    m_start->hide();
    if (m_confirmationArea != nullptr) {
        m_confirmationArea->hide();
    }
    m_close->setText(tr("Stop"));
    m_progress->show();
    m_status->setText(tr("Waiting for the authorization…"));
    m_status->show();
    m_elapsed.start();
    m_client.start(m_request);
}

void OperationDialog::finish(const QString& text, bool success)
{
    m_succeeded = success;
    m_status->setText(text);
    m_status->setStyleSheet(success ? QString() : QString("color: %1").arg(Theme::colors().error.name()));
    m_close->setText(tr("Close"));
    m_close->setEnabled(true);
    m_model.refresh();
}

void OperationDialog::reject()
{
    if (m_client.isRunning()) { // The dialog stays open until the helper has released the drive.
        m_close->setEnabled(false);
        m_status->setText(tr("Stopping…"));
        m_client.cancel();
        return;
    }
    m_succeeded ? accept() : QDialog::reject();
}

QString OperationDialog::describe(const QJsonObject& data)
{
    QStringList lines;
    const auto add = [&](const char* key, const QString& title, bool isSize = false, bool isSpeed = false) {
        const auto value = data[key];
        if (value.isUndefined()) {
            return;
        }
        auto text = value.isBool() ? (value.toBool() ? tr("yes") : tr("no")) : value.toVariant().toString();
        if (isSize || isSpeed) {
            text = formatSize(static_cast<quint64>(value.toVariant().toDouble()));
        } else if (value.isDouble()) {
            text = QString::number(value.toDouble(), 'g', 5);
        }
        lines << title + ": " + (isSpeed ? tr("%1 per second").arg(text) : text);
    };
    add("genuine", tr("The capacity is genuine"));
    add("announced", tr("Announced capacity"), true);
    if (data["verified"].isBool()) {
        add("verified", tr("Verified"));
    } else {
        add("verified", tr("Usable capacity"), true);
    }
    add("bytes", tr("Copied data"), true);
    add("readSpeed", tr("Reading speed"), false, true);
    add("writeSpeed", tr("Writing speed"), false, true);
    add("randomReads", tr("Random reads per second"));
    add("averageLatencyMs", tr("Average latency in milliseconds"));
    add("slowestLatencyMs", tr("Slowest latency in milliseconds"));
    add("method", tr("Method"));
    add("passes", tr("Passes"));
    add("hardwareErase", tr("Hardware erasure"));
    add("badBlocks", tr("Unreadable blocks"));
    add("sha256", "SHA-256");
    add("sha512", "SHA-512");
    return lines.join(u'\n');
}

} // namespace usk
