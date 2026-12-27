#include "core/usb/UsbTypes.h"

#include <QCoreApplication>

#include <array>

namespace usk {
namespace {

struct KindEntry
{
    DeviceKind kind;
    const char* id;
    const char* name;
};

constexpr std::array KINDS{
    KindEntry{DeviceKind::Controller, "controller", QT_TRANSLATE_NOOP("Core", "USB controller")},
    KindEntry{DeviceKind::Hub, "hub", QT_TRANSLATE_NOOP("Core", "Hub")},
    KindEntry{DeviceKind::Storage, "storage", QT_TRANSLATE_NOOP("Core", "Storage")},
    KindEntry{DeviceKind::Camera, "camera", QT_TRANSLATE_NOOP("Core", "Camera")},
    KindEntry{DeviceKind::Audio, "audio", QT_TRANSLATE_NOOP("Core", "Audio")},
    KindEntry{DeviceKind::Keyboard, "keyboard", QT_TRANSLATE_NOOP("Core", "Keyboard")},
    KindEntry{DeviceKind::Mouse, "mouse", QT_TRANSLATE_NOOP("Core", "Mouse")},
    KindEntry{DeviceKind::GameController, "gamepad", QT_TRANSLATE_NOOP("Core", "Game controller")},
    KindEntry{DeviceKind::Input, "input", QT_TRANSLATE_NOOP("Core", "Input device")},
    KindEntry{DeviceKind::Printer, "printer", QT_TRANSLATE_NOOP("Core", "Printer")},
    KindEntry{DeviceKind::Scanner, "scanner", QT_TRANSLATE_NOOP("Core", "Scanner")},
    KindEntry{DeviceKind::AndroidPhone, "android", QT_TRANSLATE_NOOP("Core", "Android device")},
    KindEntry{DeviceKind::ApplePhone, "apple", QT_TRANSLATE_NOOP("Core", "Apple device")},
    KindEntry{DeviceKind::MediaDevice, "media", QT_TRANSLATE_NOOP("Core", "Photo or media device")},
    KindEntry{DeviceKind::Serial, "serial", QT_TRANSLATE_NOOP("Core", "Serial port")},
    KindEntry{DeviceKind::Network, "network", QT_TRANSLATE_NOOP("Core", "Network adapter")},
    KindEntry{DeviceKind::Bluetooth, "bluetooth", QT_TRANSLATE_NOOP("Core", "Bluetooth adapter")},
    KindEntry{DeviceKind::SmartCard, "smartcard", QT_TRANSLATE_NOOP("Core", "Smart card reader")},
    KindEntry{DeviceKind::SecurityKey, "securitykey", QT_TRANSLATE_NOOP("Core", "Security key")},
    KindEntry{DeviceKind::Firmware, "firmware", QT_TRANSLATE_NOOP("Core", "Firmware update mode")},
    KindEntry{DeviceKind::Billboard, "billboard", QT_TRANSLATE_NOOP("Core", "USB-C information")},
    KindEntry{DeviceKind::Other, "other", QT_TRANSLATE_NOOP("Core", "Other device")},
};

const KindEntry& entry(DeviceKind kind)
{
    for (const auto& item : KINDS) {
        if (item.kind == kind) {
            return item;
        }
    }
    return KINDS.back();
}

} // namespace

QString kindId(DeviceKind kind)
{
    return entry(kind).id;
}

QString kindName(DeviceKind kind)
{
    return QCoreApplication::translate("Core", entry(kind).name);
}

QString UsbEndpoint::transferType() const
{
    static constexpr std::array names{"Control", "Isochronous", "Bulk", "Interrupt"};
    return names[attributes & 0x03];
}

QString UsbInterface::className() const
{
    if (classCode == 0x08) {
        switch (protocolCode) {
        case 0x50:
            return "Mass Storage (BOT)";
        case 0x62:
            return "Mass Storage (UASP)";
        default:
            break;
        }
    }
    if (classCode == 0x03 && subclassCode == 1 && protocolCode >= 1 && protocolCode <= 2) {
        return protocolCode == 1 ? "HID (Keyboard)" : "HID (Mouse)";
    }
    if (classCode == 0xff && subclassCode == 0x42) {
        return protocolCode == 3 ? "Vendor Specific (Fastboot)" : "Vendor Specific (ADB)";
    }
    return usbClassName(classCode);
}

QString usbClassName(quint8 classCode)
{
    switch (classCode) {
    case 0x00:
        return "Defined by the interfaces";
    case 0x01:
        return "Audio";
    case 0x02:
        return "Communications";
    case 0x03:
        return "HID";
    case 0x05:
        return "Physical";
    case 0x06:
        return "Still Image (PTP/MTP)";
    case 0x07:
        return "Printer";
    case 0x08:
        return "Mass Storage";
    case 0x09:
        return "Hub";
    case 0x0a:
        return "CDC Data";
    case 0x0b:
        return "Smart Card";
    case 0x0d:
        return "Content Security";
    case 0x0e:
        return "Video";
    case 0x0f:
        return "Personal Healthcare";
    case 0x10:
        return "Audio/Video";
    case 0x11:
        return "Billboard";
    case 0x12:
        return "USB-C Bridge";
    case 0xdc:
        return "Diagnostic";
    case 0xe0:
        return "Wireless Controller";
    case 0xef:
        return "Miscellaneous";
    case 0xfe:
        return "Application Specific";
    case 0xff:
        return "Vendor Specific";
    default:
        return QString("Class 0x%1").arg(classCode, 2, 16, QChar('0'));
    }
}

QString hex4(quint16 value)
{
    return QString("%1").arg(value, 4, 16, QChar('0'));
}

QString bcdVersion(quint16 value)
{
    const int minor = value >> 4 & 0xf;
    const int patch = value & 0xf;
    auto text = QString("%1.%2").arg(value >> 8, 0, 16).arg(minor);
    return patch != 0 ? text + QString::number(patch) : text;
}

QString UsbDevice::displayName() const
{
    if (!product.isEmpty()) {
        return product;
    }
    if (!productName.isEmpty()) {
        return productName;
    }
    const auto maker = !manufacturer.isEmpty() ? manufacturer : vendorName;
    return maker.isEmpty() ? kindName(kind) : maker + " – " + kindName(kind);
}

QString UsbDevice::identifier() const
{
    return hex4(vendorId) + ':' + hex4(productId);
}

QString UsbDevice::node() const
{
    return QString("/dev/bus/usb/%1/%2").arg(bus, 3, 10, QChar('0')).arg(address, 3, 10, QChar('0'));
}

QString UsbDevice::speedName() const
{
    if (speedMbps <= 0) {
        return "?";
    }
    if (speedMbps < 2) {
        return "USB 1.x Low Speed (1.5 Mbit/s)";
    }
    if (speedMbps < 100) {
        return "USB 1.x Full Speed (12 Mbit/s)";
    }
    if (speedMbps < 1000) {
        return "USB 2.0 High Speed (480 Mbit/s)";
    }
    const int gigabits = static_cast<int>(speedMbps / 1000);
    return QString("USB 3.x (%1 Gbit/s)").arg(gigabits);
}

QStringList UsbDevice::drivers() const
{
    QStringList names;
    if (!controllerDriver.isEmpty()) {
        names << controllerDriver;
    }
    for (const auto& interface : interfaces) {
        if (!interface.driver.isEmpty() && !names.contains(interface.driver)) {
            names << interface.driver;
        }
    }
    return names;
}

QString UsbDevice::parentId() const
{
    if (isRootHub()) {
        return {};
    }
    const auto dot = id.lastIndexOf(u'.');
    return dot > 0 ? id.left(dot) : "usb" + id.section(u'-', 0, 0);
}

} // namespace usk
