#include "gui/pages/DevicesPage.h"

#include "core/common/FileSystem.h"
#include "core/devices/Inspector.h"
#include "gui/Async.h"
#include "gui/Theme.h"
#include "gui/widgets/Widgets.h"

#include <QClipboard>
#include <QFileDialog>
#include <QGuiApplication>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLineEdit>
#include <QSplitter>
#include <QTreeWidget>

#include <functional>

namespace usk {
namespace {

QString iconFor(DeviceKind kind)
{
    static const QMap<DeviceKind, QString> icons{
        {DeviceKind::Controller, "devices"}, {DeviceKind::Hub, "hub"},          {DeviceKind::Storage, "storage"},
        {DeviceKind::Camera, "camera"},      {DeviceKind::Audio, "audio"},      {DeviceKind::Keyboard, "keyboard"},
        {DeviceKind::Mouse, "mouse"},        {DeviceKind::Printer, "printer"},  {DeviceKind::Scanner, "printer"},
        {DeviceKind::AndroidPhone, "phone"}, {DeviceKind::ApplePhone, "phone"}, {DeviceKind::MediaDevice, "phone"},
        {DeviceKind::Serial, "serial"},      {DeviceKind::Network, "network"},  {DeviceKind::SmartCard, "lock"},
        {DeviceKind::SecurityKey, "lock"}};
    return icons.value(kind, "usb");
}

} // namespace

QString pageFor(DeviceKind kind)
{
    switch (kind) {
    case DeviceKind::Storage:
        return "storage";
    case DeviceKind::Camera:
        return "camera";
    case DeviceKind::Audio:
        return "audio";
    case DeviceKind::Printer:
    case DeviceKind::Scanner:
        return "printer";
    case DeviceKind::AndroidPhone:
    case DeviceKind::ApplePhone:
    case DeviceKind::MediaDevice:
        return "phone";
    case DeviceKind::Serial:
    case DeviceKind::Keyboard:
    case DeviceKind::Mouse:
    case DeviceKind::GameController:
    case DeviceKind::Input:
        return "serial";
    default:
        return {};
    }
}

DevicesPage::DevicesPage(AppModel& model, QWidget* parent) : QWidget(parent), m_model(model)
{
    setObjectName("page");
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 20, 24, 20);
    layout->setSpacing(10);
    auto* heading = textLabel(tr("USB devices"));
    heading->setObjectName("pageTitle");
    layout->addWidget(heading);
    auto* row = new QHBoxLayout;
    m_summary = mutedLabel({});
    row->addWidget(m_summary, 1);
    m_search = new QLineEdit;
    m_search->setObjectName("search");
    m_search->setPlaceholderText(tr("Search a name, an identifier or a driver"));
    m_search->setClearButtonEnabled(true);
    m_search->setMinimumWidth(180);
    row->addWidget(m_search, 1);
    auto* refresh = iconButton("refresh", {}, tr("Refresh"));
    row->addWidget(refresh);
    layout->addLayout(row);

    auto* splitter = new QSplitter(Qt::Vertical);
    m_tree = new QTreeWidget;
    m_tree->setObjectName("deviceTree");
    m_tree->setHeaderLabels({tr("Device"), tr("Type"), tr("Identifier"), tr("Driver"), tr("Speed"), tr("Port")});
    m_tree->setAccessibleName(tr("USB devices"));
    m_tree->setUniformRowHeights(true);
    m_tree->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    splitter->addWidget(m_tree);

    auto* bottom = new QWidget;
    auto* details = new QVBoxLayout(bottom);
    details->setContentsMargins(0, 10, 0, 0);
    m_title = textLabel({});
    m_title->setObjectName("cardTitle");
    details->addWidget(m_title);
    m_tool = primaryButton(tr("Test this device"));
    m_tool->setObjectName("tool");
    m_copy = new QPushButton(tr("Copy the details"));
    m_save = new QPushButton(tr("Export (JSON)…"));
    details->addWidget(buttonRow({m_tool, m_copy, m_save}));
    m_details = new QTreeWidget;
    m_details->setObjectName("details");
    m_details->setHeaderLabels({tr("Property"), tr("Value")});
    m_details->setAccessibleName(tr("Details of the device"));
    m_details->setWordWrap(true);
    m_details->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    details->addWidget(m_details, 1);
    splitter->addWidget(bottom);
    splitter->setSizes({360, 320});
    splitter->setChildrenCollapsible(false);
    layout->addWidget(splitter, 1);

    connect(refresh, &QToolButton::clicked, &model, &AppModel::refresh);
    connect(&model, &AppModel::changed, this, &DevicesPage::reload);
    connect(m_search, &QLineEdit::textChanged, this, &DevicesPage::filter);
    connect(m_tree, &QTreeWidget::currentItemChanged, this, &DevicesPage::showDevice);
    connect(m_tool, &QPushButton::clicked, this, [this] {
        if (const auto device = findDevice(m_model.devices(), selectedId())) {
            emit toolRequested(pageFor(device->kind));
        }
    });
    connect(m_copy, &QPushButton::clicked, this, [this] { QGuiApplication::clipboard()->setText(m_report); });
    connect(m_save, &QPushButton::clicked, this, [this] {
        const auto path =
            QFileDialog::getSaveFileName(this, tr("Export the details"), "usb-device.json", "JSON (*.json)");
        if (path.isEmpty()) {
            return;
        }
        if (const auto saved = writePrivateFile(path, m_json); !saved) {
            showError(this, saved.error());
        }
    });
    reload();
}

QString DevicesPage::selectedId() const
{
    const auto* item = m_tree->currentItem();
    return item != nullptr ? item->data(0, Qt::UserRole).toString() : QString();
}

void DevicesPage::reload()
{
    const auto selected = selectedId();
    {
        const QSignalBlocker blocker(m_tree);
        m_tree->clear();
        QHash<QString, QTreeWidgetItem*> items;
        int hubs = 0;
        for (const auto& device : m_model.devices()) { // The parents come first.
            auto* parent = items.value(device.parentId());
            auto* item = parent != nullptr ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(m_tree);
            items[device.id] = item;
            hubs += device.isHub() ? 1 : 0;
            auto name = device.displayName();
            if (device.isHub()) {
                name += " (" + tr("%1 ports").arg(device.portCount) + ")";
            }
            item->setText(0, name);
            item->setIcon(0, Theme::icon(iconFor(device.kind)));
            item->setText(1, kindName(device.kind));
            item->setText(2, device.identifier());
            item->setText(3, device.drivers().isEmpty() ? tr("none") : device.drivers().join(", "));
            item->setText(4, device.speedName());
            item->setText(5, device.id);
            item->setData(0, Qt::UserRole, device.id);
        }
        m_tree->expandAll();
        m_summary->setText(tr("%1 devices and %2 hubs or controllers").arg(m_model.devices().size() - hubs).arg(hubs));
    }
    filter();
    select(selected);
}

void DevicesPage::select(const QString& id)
{
    for (QTreeWidgetItemIterator it(m_tree); *it != nullptr; ++it) {
        if ((*it)->data(0, Qt::UserRole).toString() == id) {
            m_tree->setCurrentItem(*it);
            break;
        }
    }
    showDevice();
}

void DevicesPage::filter()
{
    const auto text = m_search->text().trimmed();
    // A device stays visible with its parents, so its position is always known.
    const std::function<bool(QTreeWidgetItem*)> apply = [&](QTreeWidgetItem* item) {
        bool visible = text.isEmpty();
        for (int column = 0; column < m_tree->columnCount() && !visible; ++column) {
            visible = item->text(column).contains(text, Qt::CaseInsensitive);
        }
        for (int i = 0; i < item->childCount(); ++i) {
            visible = apply(item->child(i)) || visible;
        }
        item->setHidden(!visible);
        return visible;
    };
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        apply(m_tree->topLevelItem(i));
    }
}

void DevicesPage::showDevice()
{
    const auto device = findDevice(m_model.devices(), selectedId());
    m_copy->setEnabled(device.has_value());
    m_save->setEnabled(device.has_value());
    m_tool->setVisible(device && !pageFor(device->kind).isEmpty());
    if (!device) {
        m_title->setText(tr("Select a device to see its details."));
        m_details->clear();
        return;
    }
    m_title->setText(device->displayName());
    runAsync(
        this,
        [&runner = m_model.services().runner, copy = *device] {
            return InspectorRegistry::createDefault(runner).inspect(copy);
        },
        [this, id = device->id](const DeviceReport& report) {
            if (selectedId() != id) {
                return; // The answer of a slow program for the previous selection.
            }
            m_report = toPlainText(report);
            m_json = QJsonDocument(toJson(report)).toJson();
            m_details->clear();
            for (const auto& section : report) {
                auto* parent = new QTreeWidgetItem(m_details, {section.title.localized()});
                parent->setFirstColumnSpanned(true);
                auto font = parent->font(0);
                font.setBold(true);
                parent->setFont(0, font);
                for (const auto& row : section.rows) {
                    auto* item = new QTreeWidgetItem(parent, {row.name.localized(), row.value});
                    item->setToolTip(1, row.value);
                }
            }
            m_details->expandAll();
        });
}

} // namespace usk
