#include "core/usb/UsbInventory.h"

#include "core/common/FileSystem.h"
#include "core/usb/DescriptorParser.h"
#include "core/usb/DeviceClassifier.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>
#include <functional>

namespace usk {

SysfsUsbInventory::SysfsUsbInventory(QString sysfsRoot, UsbIds ids, QString modulesDirectory)
    : m_root(std::move(sysfsRoot)), m_ids(std::move(ids)),
      m_drivers(modulesDirectory.isEmpty() ? std::make_unique<DriverResolver>()
                                           : std::make_unique<DriverResolver>(modulesDirectory))
{
}

UsbInterface SysfsUsbInventory::readInterface(const QString& path) const
{
    const auto number = [&path](const char* name) { return static_cast<quint8>(readNumber(path + '/' + name, 16)); };
    UsbInterface interface;
    interface.sysfsPath = path;
    interface.number = number("bInterfaceNumber");
    interface.alternateSetting = static_cast<int>(readNumber(path + "/bAlternateSetting"));
    interface.classCode = number("bInterfaceClass");
    interface.subclassCode = number("bInterfaceSubClass");
    interface.protocolCode = number("bInterfaceProtocol");
    interface.name = readText(path + "/interface");
    interface.driver = linkName(path + "/driver");
    interface.modalias = readText(path + "/modalias");
    interface.supportedDrivers = m_drivers->modulesFor(interface.modalias);
    return interface;
}

UsbDevice SysfsUsbInventory::readDevice(const QString& id) const
{
    const QString path = m_root + "/bus/usb/devices/" + id;
    const auto text = [&path](const char* name) { return readText(path + '/' + name); };
    const auto hexadecimal = [&path](const char* name) {
        return static_cast<quint16>(readNumber(path + '/' + name, 16));
    };

    UsbDevice device;
    device.id = id;
    device.sysfsPath = QFileInfo(path).canonicalFilePath();
    device.bus = text("busnum").toInt();
    device.address = text("devnum").toInt();
    device.port = id.startsWith("usb") ? QString() : id.section(u'-', 1);
    device.vendorId = hexadecimal("idVendor");
    device.productId = hexadecimal("idProduct");
    device.deviceVersion = hexadecimal("bcdDevice");
    device.deviceClass = static_cast<quint8>(hexadecimal("bDeviceClass"));
    device.manufacturer = text("manufacturer");
    device.product = text("product");
    device.serial = text("serial");
    device.vendorName = m_ids.vendor(device.vendorId);
    device.productName = m_ids.product(device.vendorId, device.productId);
    device.speedMbps = text("speed").toDouble();
    device.authorized = text("authorized") != "0";
    device.removable = text("removable") != "fixed";
    device.portCount = text("maxchild").toInt();
    device.configurations = text("bNumConfigurations").toInt();
    device.powerControl = text("power/control");
    // "500mA". The kernel already applied the unit of the specification.
    device.maxPowerMilliamps = text("bMaxPower").remove("mA").toInt();
    device.selfPowered = (readNumber(path + "/bmAttributes", 16) & 0x40) != 0;
    if (device.isRootHub()) {
        device.controllerDriver = linkName(QFileInfo(device.sysfsPath).path() + "/driver");
    }

    const auto descriptors = parseDescriptors(readBytes(path + "/descriptors"));
    if (descriptors) {
        device.usbVersion = descriptors->usbVersion;
    }
    const auto interfaces =
        QDir(path).entryList({id.startsWith("usb") ? id.mid(3) + "-0:*" : id + ":*"}, QDir::Dirs, QDir::Name);
    for (const auto& name : interfaces) {
        auto interface = readInterface(path + '/' + name);
        if (descriptors) {
            for (const auto& described : descriptors->interfaces) {
                if (described.number == interface.number && described.alternateSetting == interface.alternateSetting) {
                    interface.endpoints = described.endpoints;
                }
            }
        }
        device.interfaces << interface;
    }
    DeviceClassifier::classify(device);
    return device;
}

QList<UsbDevice> SysfsUsbInventory::devices() const
{
    static const QRegularExpression pattern(R"(^(usb\d+|\d+-\d+(\.\d+)*)$)");
    auto names = QDir(m_root + "/bus/usb/devices").entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    names = names.filter(pattern);
    std::ranges::sort(names, portOrder);

    QList<UsbDevice> result;
    result.reserve(names.size());
    for (const auto& name : names) {
        auto device = readDevice(name);
        if (device.bus > 0) { // Otherwise it was removed during the enumeration.
            result << std::move(device);
        }
    }
    return result;
}

bool portOrder(const QString& left, const QString& right)
{
    const auto key = [](const QString& id) {
        QList<int> numbers;
        if (id.startsWith("usb")) {
            return QList<int>{id.mid(3).toInt()};
        }
        numbers << id.section(u'-', 0, 0).toInt();
        for (const auto& part : id.section(u'-', 1).split(u'.')) {
            numbers << part.toInt();
        }
        return numbers;
    };
    const auto a = key(left);
    const auto b = key(right);
    return std::ranges::lexicographical_compare(a, b);
}

std::optional<UsbDevice> findDevice(const QList<UsbDevice>& devices, const QString& id)
{
    const auto found = std::ranges::find(devices, id, &UsbDevice::id);
    return found != devices.end() ? std::optional(*found) : std::nullopt;
}

QString formatTree(const QList<UsbDevice>& devices)
{
    QString text;
    const std::function<void(const QString&, const QString&)> append = [&](const QString& parent,
                                                                           const QString& prefix) {
        QList<UsbDevice> children;
        std::ranges::copy_if(devices, std::back_inserter(children),
                             [&](const UsbDevice& d) { return d.parentId() == parent; });
        for (qsizetype i = 0; i < children.size(); ++i) {
            const auto& device = children[i];
            const bool last = i + 1 == children.size();
            const bool root = device.isRootHub();
            const auto drivers = device.drivers();
            text += prefix +
                    (root   ? ""
                     : last ? "└── "
                            : "├── ") +
                    QString("%1 [%2] %3 | %4 | %5 | %6")
                        .arg(device.id, device.identifier(), device.displayName(), kindName(device.kind),
                             device.speedName(), drivers.isEmpty() ? "-" : drivers.join(", "));
            if (device.portCount > 0) {
                text += QString(" | %1 ports").arg(device.portCount);
            }
            text += '\n';
            append(device.id, root ? prefix : prefix + (last ? "    " : "│   "));
        }
    };
    append({}, {});
    return text;
}

} // namespace usk
