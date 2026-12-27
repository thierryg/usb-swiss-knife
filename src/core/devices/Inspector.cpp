#include "core/devices/Inspector.h"

#include "core/common/FileSystem.h"
#include "core/common/Units.h"
#include "core/devices/HidReport.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>

namespace usk {
namespace {

/// Base of the inspectors that read sysfs.
class SysfsInspector : public IDeviceInspector
{
public:
    explicit SysfsInspector(SystemPaths paths) : m_paths(std::move(paths)) {}

protected:
    /// Nodes of a class that belong to the device, such as "ttyUSB0" for the class "tty".
    [[nodiscard]] QStringList nodesOf(const UsbDevice& device, const QString& subsystem) const
    {
        QStringList names;
        const QString directory = m_paths.sysfs + "/class/" + subsystem;
        for (const auto& name : QDir(directory).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            const auto path = QFileInfo(directory + '/' + name).canonicalFilePath();
            // An interface "3-2:1.0" belongs to the device "3-2", but the device "3-2.1" does not.
            for (const auto& interface : device.interfaces) {
                if (path.startsWith(QFileInfo(interface.sysfsPath).canonicalFilePath() + '/')) {
                    names << name;
                    break;
                }
            }
        }
        return names;
    }
    SystemPaths m_paths;
};

class HubInspector final : public SysfsInspector
{
public:
    using SysfsInspector::SysfsInspector;
    bool supports(const UsbDevice& device) const override { return device.portCount > 0; }
    DeviceReport inspect(const UsbDevice& device) const override
    {
        ReportSection section{USK_TEXT("Ports")};
        const QDir directory(device.sysfsPath);
        QDirIterator iterator(device.sysfsPath, {"*-port*"}, QDir::Dirs | QDir::NoDotAndDotDot,
                              QDirIterator::Subdirectories);
        QMap<int, QString> ports;
        while (iterator.hasNext()) {
            const auto path = iterator.next();
            // Only the ports of this hub: ".../3-2:1.0/3-2-port1".
            if (directory.relativeFilePath(path).count(u'/') != 1) {
                continue;
            }
            const auto child = linkName(path + "/device");
            const auto type = readText(path + "/connect_type");
            const auto overcurrent = readNumber(path + "/over_current_count");
            auto text = child.isEmpty() ? QString("–") : child;
            if (!type.isEmpty() && type != "unknown") {
                text += " (" + type + ')';
            }
            if (overcurrent > 0) {
                text += QString(", over-current: %1").arg(overcurrent);
            }
            ports[path.section("-port", -1).toInt()] = text;
        }
        for (auto it = ports.cbegin(); it != ports.cend(); ++it) {
            section.rows << ReportRow{{USK_TEXT("Port %1"), {QString::number(it.key())}}, it.value()};
        }
        return {section};
    }
};

class NetworkInspector final : public SysfsInspector
{
public:
    using SysfsInspector::SysfsInspector;
    bool supports(const UsbDevice& device) const override
    {
        return device.has(DeviceKind::Network) || !nodesOf(device, "net").isEmpty();
    }
    DeviceReport inspect(const UsbDevice& device) const override
    {
        DeviceReport report;
        for (const auto& name : nodesOf(device, "net")) {
            const auto path = m_paths.sysfs + "/class/net/" + name;
            ReportSection section{{USK_TEXT("Network interface %1"), {name}}};
            section.add(USK_TEXT("Type"), QFileInfo::exists(path + "/wireless") ? "Wi-Fi" : "Ethernet");
            section.add(USK_TEXT("State"), readText(path + "/operstate"));
            section.add(USK_TEXT("MAC address"), readText(path + "/address"));
            if (const auto speed = readText(path + "/speed").toInt(); speed > 0) {
                section.add(USK_TEXT("Speed"), QString("%1 Mbit/s").arg(speed));
            }
            section.add(USK_TEXT("Received"), formatSize(readNumber(path + "/statistics/rx_bytes")));
            section.add(USK_TEXT("Sent"), formatSize(readNumber(path + "/statistics/tx_bytes")));
            const auto errors = readNumber(path + "/statistics/rx_errors") + readNumber(path + "/statistics/tx_errors");
            section.add(USK_TEXT("Errors"), QString::number(errors));
            report << section;
        }
        return report;
    }
};

class SerialInspector final : public SysfsInspector
{
public:
    using SysfsInspector::SysfsInspector;
    bool supports(const UsbDevice& device) const override
    {
        return device.has(DeviceKind::Serial) || !nodesOf(device, "tty").isEmpty();
    }
    DeviceReport inspect(const UsbDevice& device) const override
    {
        ReportSection section{USK_TEXT("Serial ports")};
        for (const auto& name : nodesOf(device, "tty")) {
            const QFileInfo node(m_paths.dev + '/' + name);
            section.add(USK_TEXT("Node"), node.filePath() + (node.isWritable() ? "" : " (" + node.group() + ')'));
        }
        return {section};
    }
};

class HidInspector final : public SysfsInspector
{
public:
    using SysfsInspector::SysfsInspector;
    bool supports(const UsbDevice& device) const override
    {
        for (const auto& interface : device.interfaces) {
            if (interface.classCode == 0x03) {
                return true;
            }
        }
        return false;
    }
    DeviceReport inspect(const UsbDevice& device) const override
    {
        ReportSection functions{USK_TEXT("Input functions")};
        for (const auto& interface : device.interfaces) {
            // The descriptor is in the directory of the HID device: "0003:046D:C31C.0001".
            const QDir directory(interface.sysfsPath);
            for (const auto& name : directory.entryList({"*:*:*.*"}, QDir::Dirs | QDir::NoDotAndDotDot)) {
                const auto descriptor = readBytes(directory.filePath(name) + "/report_descriptor", 65536);
                QStringList names;
                for (const auto& collection : parseHidDescriptor(descriptor)) {
                    if (!names.contains(collection.name())) {
                        names << collection.name();
                    }
                }
                if (!names.isEmpty()) {
                    functions.rows << ReportRow{{USK_TEXT("Interface %1"), {QString::number(interface.number)}},
                                                names.join(", ")};
                }
            }
        }
        for (const auto& name : nodesOf(device, "input")) {
            if (name.startsWith("event")) {
                functions.add(USK_TEXT("Node"), m_paths.dev + "/input/" + name + " – " +
                                                    readText(m_paths.sysfs + "/class/input/" + name + "/device/name"));
            }
        }
        return {functions};
    }
};

class PrinterInspector final : public SysfsInspector
{
public:
    using SysfsInspector::SysfsInspector;
    bool supports(const UsbDevice& device) const override { return device.has(DeviceKind::Printer); }
    DeviceReport inspect(const UsbDevice& device) const override
    {
        ReportSection section{USK_TEXT("Printer")};
        for (const auto& interface : device.interfaces) {
            // "MFG:HP;MDL:LaserJet;CMD:PCL,PDF;" (IEEE 1284)
            const auto text = readText(interface.sysfsPath + "/ieee1284_id");
            for (const auto& item : text.split(u';', Qt::SkipEmptyParts)) {
                const auto key = item.section(u':', 0, 0).trimmed().toUpper();
                const auto value = item.section(u':', 1);
                if (key == "MFG" || key == "MANUFACTURER") {
                    section.add(USK_TEXT("Manufacturer"), value);
                } else if (key == "MDL" || key == "MODEL") {
                    section.add(USK_TEXT("Model"), value);
                } else if (key == "CMD" || key == "COMMAND SET") {
                    section.add(USK_TEXT("Languages"), value);
                }
            }
            if (interface.classCode == 0x07) {
                section.add(USK_TEXT("Driverless printing (IPP over USB)"),
                            interface.protocolCode == 0x04 ? "IPP-USB" : "–");
            }
        }
        return {section};
    }
};

class BluetoothInspector final : public SysfsInspector
{
public:
    using SysfsInspector::SysfsInspector;
    bool supports(const UsbDevice& device) const override { return device.has(DeviceKind::Bluetooth); }
    DeviceReport inspect(const UsbDevice& device) const override
    {
        ReportSection section{USK_TEXT("Bluetooth")};
        for (const auto& name : nodesOf(device, "bluetooth")) {
            section.add(USK_TEXT("Adapter"), name);
        }
        return {section};
    }
};

/// Firmware that the Linux Vendor Firmware Service can update.
class FirmwareInspector final : public IDeviceInspector
{
public:
    explicit FirmwareInspector(const IProcessRunner& runner) : m_runner(runner) {}
    bool supports(const UsbDevice& device) const override { return !device.isRootHub(); }
    DeviceReport inspect(const UsbDevice& device) const override
    {
        ReportSection section{USK_TEXT("Firmware")};
        section.add(USK_TEXT("Version announced by the device"), bcdVersion(device.deviceVersion));
        const auto output = m_runner.run({"fwupdmgr", {"get-devices", "--json"}});
        if (output && output->succeeded()) {
            const auto identifier = QString("USB:0x%1").arg(hex4(device.vendorId)).toUpper().replace("0X", "0x");
            const auto devices = QJsonDocument::fromJson(output->standardOutput)["Devices"].toArray();
            for (const auto& value : devices) {
                const auto object = value.toObject();
                const auto text = QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
                const bool sameProduct =
                    text.contains(QString("VID_%1&PID_%2").arg(hex4(device.vendorId), hex4(device.productId)),
                                  Qt::CaseInsensitive) ||
                    (text.contains(identifier, Qt::CaseInsensitive) &&
                     object["Name"].toString().compare(device.displayName(), Qt::CaseInsensitive) == 0);
                if (sameProduct) {
                    section.add(USK_TEXT("Version known by fwupd"), object["Version"].toString());
                    bool updatable = false;
                    for (const auto& flag : object["Flags"].toArray()) {
                        updatable = updatable || flag.toString() == "updatable";
                    }
                    section.add(USK_TEXT("Can be updated with fwupd"), updatable ? "✓" : "–");
                }
            }
        }
        return {section};
    }

private:
    const IProcessRunner& m_runner;
};

} // namespace

DeviceReport describeDevice(const UsbDevice& device)
{
    ReportSection identity{USK_TEXT("Identity")};
    QStringList functions;
    for (const auto kind : device.functions) {
        functions << kindName(kind);
    }
    identity.add(USK_TEXT("Type"), functions.isEmpty() ? kindName(device.kind) : functions.join(", "));
    identity.add(USK_TEXT("Identifier"), device.identifier());
    identity.add(USK_TEXT("Manufacturer"), device.manufacturer);
    identity.add(USK_TEXT("Product"), device.product);
    identity.add(USK_TEXT("Registered vendor"), device.vendorName);
    identity.add(USK_TEXT("Registered product"), device.productName);
    identity.add(USK_TEXT("Serial number"), device.serial);
    identity.add(USK_TEXT("Class"), usbClassName(device.deviceClass));

    ReportSection connection{USK_TEXT("Connection")};
    connection.add(USK_TEXT("Port"), device.id);
    connection.add(USK_TEXT("Node"), device.node());
    connection.add(USK_TEXT("Speed"), device.speedName());
    if (device.usbVersion != 0) {
        connection.add(USK_TEXT("USB version"), bcdVersion(device.usbVersion));
    }
    connection.add(USK_TEXT("Power"),
                   QString("%1 mA%2").arg(device.maxPowerMilliamps).arg(device.selfPowered ? " (self-powered)" : ""));
    connection.add(USK_TEXT("Power management"), device.powerControl);

    DeviceReport report{identity, connection};
    for (const auto& interface : device.interfaces) {
        ReportSection section{{USK_TEXT("Interface %1"), {QString::number(interface.number)}}};
        section.add(USK_TEXT("Class"), QString("%1 (%2/%3/%4)")
                                           .arg(interface.className())
                                           .arg(interface.classCode, 2, 16, QChar('0'))
                                           .arg(interface.subclassCode, 2, 16, QChar('0'))
                                           .arg(interface.protocolCode, 2, 16, QChar('0')));
        section.add(USK_TEXT("Name"), interface.name);
        section.add(USK_TEXT("Driver in use"), interface.driver.isEmpty() ? "–" : interface.driver);
        section.add(USK_TEXT("Supported by"), interface.supportedDrivers.join(", "));
        QStringList endpoints;
        for (const auto& endpoint : interface.endpoints) {
            endpoints << QString("0x%1 %2 %3 (%4 B)")
                             .arg(endpoint.address, 2, 16, QChar('0'))
                             .arg(endpoint.isInput() ? "IN" : "OUT", endpoint.transferType())
                             .arg(endpoint.maxPacketSize & 0x7ff);
        }
        section.add(USK_TEXT("Endpoints"), endpoints.join("; "));
        report << section;
    }
    return report;
}

InspectorRegistry InspectorRegistry::createDefault(const IProcessRunner& runner, const SystemPaths& paths)
{
    InspectorRegistry registry;
    registry.add(std::make_unique<HubInspector>(paths));
    registry.add(std::make_unique<NetworkInspector>(paths));
    registry.add(std::make_unique<SerialInspector>(paths));
    registry.add(std::make_unique<HidInspector>(paths));
    registry.add(std::make_unique<PrinterInspector>(paths));
    registry.add(std::make_unique<BluetoothInspector>(paths));
    registry.add(std::make_unique<FirmwareInspector>(runner));
    return registry;
}

void InspectorRegistry::add(std::unique_ptr<IDeviceInspector> inspector)
{
    m_inspectors.push_back(std::move(inspector));
}

DeviceReport InspectorRegistry::inspect(const UsbDevice& device) const
{
    auto report = describeDevice(device);
    for (const auto& inspector : m_inspectors) {
        if (!inspector->supports(device)) {
            continue;
        }
        for (const auto& section : inspector->inspect(device)) {
            if (!section.rows.isEmpty()) {
                report << section;
            }
        }
    }
    return report;
}

} // namespace usk
