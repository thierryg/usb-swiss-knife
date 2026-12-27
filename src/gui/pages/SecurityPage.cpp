#include "gui/pages/SecurityPage.h"

#include "core/common/FileSystem.h"
#include "core/security/SupportBundle.h"
#include "gui/Async.h"
#include "gui/Theme.h"
#include "gui/widgets/Widgets.h"

#include <QCheckBox>
#include <QFileDialog>
#include <QHeaderView>
#include <QMessageBox>
#include <QTabWidget>
#include <QTreeWidget>

#include <algorithm>
#include <ranges>

namespace usk {

SecurityPage::SecurityPage(AppModel& model, QWidget* parent) : QWidget(parent), m_model(model)
{
    setObjectName("page");
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 20, 24, 20);
    layout->setSpacing(10);
    auto* heading = textLabel(tr("Security and diagnostics"));
    heading->setObjectName("pageTitle");
    layout->addWidget(heading);
    m_summary = mutedLabel({});
    layout->addWidget(m_summary);
    auto* tabs = new QTabWidget;

    m_findings = new QTreeWidget;
    m_findings->setObjectName("findings");
    m_findings->setHeaderLabels({tr("Finding"), tr("Device")});
    m_findings->setWordWrap(true);
    m_findings->header()->setStretchLastSection(false);
    m_findings->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_findings->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    tabs->addTab(m_findings, tr("Findings"));

    auto* history = new QWidget;
    auto* historyLayout = new QVBoxLayout(history);
    m_events = new QTreeWidget;
    m_events->setObjectName("events");
    m_events->setRootIsDecorated(false);
    m_events->setHeaderLabels({tr("Date"), tr("Event"), tr("Device"), tr("Identifier"), tr("Port")});
    m_events->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    historyLayout->addWidget(m_events);
    auto* clear = new QPushButton(tr("Delete the history…"));
    historyLayout->addWidget(buttonRow({clear}));
    tabs->addTab(history, tr("Connections"));

    m_dependencies = new QTreeWidget;
    m_dependencies->setObjectName("dependencies");
    m_dependencies->setRootIsDecorated(false);
    m_dependencies->setHeaderLabels({tr("Program"), tr("Use"), tr("State")});
    m_dependencies->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    tabs->addTab(m_dependencies, tr("Installed programs"));
    layout->addWidget(tabs, 1);
    auto* report = new QPushButton(tr("Create a technical report…"));
    report->setObjectName("report");
    layout->addWidget(buttonRow({report}));

    connect(&model, &AppModel::changed, this, &SecurityPage::reload);
    connect(m_findings, &QTreeWidget::itemDoubleClicked, this, [this](const QTreeWidgetItem* item) {
        if (const auto id = item->data(0, Qt::UserRole).toString(); !id.isEmpty()) {
            emit deviceRequested(id);
        }
    });
    connect(clear, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, "USB Swiss Knife", tr("Delete the history and the known devices?")) ==
            QMessageBox::Yes) {
            if (const auto status = m_model.history().clear(); !status) {
                showError(this, status.error());
            }
            reload();
        }
    });
    connect(report, &QPushButton::clicked, this, &SecurityPage::createReport);
    showDependencies();
    reload();
}

void SecurityPage::reload()
{
    auto findings = m_model.findings();
    std::ranges::stable_sort(findings, std::greater{}, &Finding::severity);
    m_findings->clear();
    for (const auto& finding : std::as_const(findings)) {
        const auto device = findDevice(m_model.devices(), finding.deviceId);
        auto* item = new QTreeWidgetItem(
            m_findings, {finding.message.localized(), device ? device->displayName() : tr("computer")});
        item->setIcon(0, finding.severity == Severity::Critical  ? Theme::icon("warning", &Theme::Colors::error)
                         : finding.severity == Severity::Warning ? Theme::icon("warning", &Theme::Colors::warning)
                                                                 : Theme::icon("about", &Theme::Colors::info));
        item->setToolTip(0, finding.message.localized());
        item->setData(0, Qt::UserRole, finding.deviceId);
        auto* advice = new QTreeWidgetItem(item, {finding.advice.localized()});
        advice->setToolTip(0, finding.advice.localized());
        advice->setForeground(0, Theme::colors().muted);
        advice->setData(0, Qt::UserRole, finding.deviceId);
    }
    m_findings->expandAll();
    const auto critical = std::ranges::count(findings, Severity::Critical, &Finding::severity);
    m_summary->setText(findings.isEmpty() ? tr("No problem was found.")
                       : critical > 0     ? tr("Critical problems: %1").arg(critical)
                                          : tr("Points to verify: %1").arg(findings.size()));
    m_events->clear();
    const auto& events = m_model.history().events();
    for (const auto& event : events | std::views::reverse | std::views::take(1000)) {
        new QTreeWidgetItem(m_events, {QLocale().toString(event.time.toLocalTime(), QLocale::ShortFormat),
                                       event.connected ? tr("connected") : tr("disconnected"), event.name,
                                       event.identifier, event.deviceId});
    }
}

void SecurityPage::showDependencies()
{
    for (const auto& item : checkDependencies(m_model.services().runner)) {
        auto* row = new QTreeWidgetItem(m_dependencies, {item.program, item.purpose.localized(),
                                                         item.path.isEmpty() ? tr("missing") : tr("installed")});
        row->setIcon(2, item.path.isEmpty() ? Theme::icon("warning", &Theme::Colors::warning)
                                            : Theme::icon("check", &Theme::Colors::success));
        row->setToolTip(2, item.path);
    }
}

void SecurityPage::createReport()
{
    const auto path =
        QFileDialog::getSaveFileName(this, tr("Create a technical report"), "usb-report.json", "JSON (*.json)");
    if (path.isEmpty()) {
        return;
    }
    const bool anonymous =
        QMessageBox::question(
            this, "USB Swiss Knife",
            tr("Replace the serial numbers, the names of the volumes and the names of the user and of the "
               "computer?\n\nChoose Yes before sending the report to someone.")) == QMessageBox::Yes;
    const SupportData collected{m_model.devices(), m_model.drives(), m_model.findings()};
    runAsync(
        this,
        [&runner = m_model.services().runner, collected, path, anonymous]() -> Status {
            auto complete = collected;
            complete.dependencies = checkDependencies(runner);
            complete.kernelLog = readKernelLog(runner);
            return writePrivateFile(path, createSupportBundle(complete, anonymous));
        },
        [this](const Status& status) {
            if (!status) {
                showError(this, status.error());
            } else {
                m_summary->setText(tr("The report was created."));
            }
        });
}

} // namespace usk
