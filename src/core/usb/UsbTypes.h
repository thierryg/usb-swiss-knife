/// @file UsbTypes.h
/// Value types that describe the USB devices.
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include <memory>
#include <vector>

namespace usk {

/// Main function of a device, from the point of view of the user.
enum class DeviceKind {
    Controller,
    Hub,
    Storage,
    Camera,
    Audio,
    Keyboard,
    Mouse,
    GameController,
    Input,
    Printer,
    Scanner,
    AndroidPhone,
    ApplePhone,
    MediaDevice,
    Serial,
    Network,
    Bluetooth,
    SmartCard,
    SecurityKey,
    Firmware,
    Billboard,
    Other
};

/// Stable identifier of a kind, used in JSON, in the settings and for the icons.
[[nodiscard]] QString kindId(DeviceKind kind);
/// Displayed name, in the current language.
[[nodiscard]] QString kindName(DeviceKind kind);

struct UsbEndpoint
{
    quint8 address{0};
    quint8 attributes{0};
    quint16 maxPacketSize{0};
    quint8 interval{0};

    [[nodiscard]] bool isInput() const { return (address & 0x80) != 0; }
    [[nodiscard]] QString transferType() const;
};

struct UsbInterface
{
    int number{0};
    int alternateSetting{0};
    quint8 classCode{0};
    quint8 subclassCode{0};
    quint8 protocolCode{0};
    QString name{};
    QString driver{};               ///< Driver bound now. Empty when there is none.
    QStringList supportedDrivers{}; ///< Kernel modules that declare support for the interface.
    QString modalias{};
    QString sysfsPath{};
    QList<UsbEndpoint> endpoints{};

    [[nodiscard]] QString className() const;
};

/// A connected device. The tree follows the wiring: controller, hubs, devices.
struct UsbDevice
{
    QString id; ///< Name in sysfs, such as "3-2.1". It describes the physical port.
    QString sysfsPath{};
    int bus{0};
    int address{0};
    QString port{}; ///< Path of ports, "2.1". Empty for a controller.
    quint16 vendorId{0};
    quint16 productId{0};
    quint16 deviceVersion{0}; ///< bcdDevice, usually the version of the firmware.
    quint16 usbVersion{0};    ///< bcdUSB.
    quint8 deviceClass{0};
    QString manufacturer{};
    QString product{};
    QString serial{};
    QString vendorName{};  ///< From the database usb.ids.
    QString productName{}; ///< From the database usb.ids.
    double speedMbps{0};
    int maxPowerMilliamps{0};
    bool selfPowered{false};
    bool authorized{true};
    bool removable{true};
    int portCount{0}; ///< Number of downstream ports of a hub.
    int configurations{1};
    QString controllerDriver{}; ///< Such as xhci_hcd, for a root hub only.
    QString powerControl{};     ///< "auto" when the kernel may suspend the device.
    QList<UsbInterface> interfaces{};
    DeviceKind kind{DeviceKind::Other};
    QList<DeviceKind> functions{}; ///< Every function of a composite device.

    [[nodiscard]] QString displayName() const;
    [[nodiscard]] QString identifier() const; ///< "046d:082d"
    [[nodiscard]] QString node() const;       ///< "/dev/bus/usb/003/042"
    [[nodiscard]] QString speedName() const;
    [[nodiscard]] bool isRootHub() const { return port.isEmpty(); }
    [[nodiscard]] bool isHub() const { return deviceClass == 0x09; }
    [[nodiscard]] QStringList drivers() const;
    [[nodiscard]] bool has(DeviceKind function) const { return functions.contains(function); }
    /// Identifier of the parent hub, or an empty string.
    [[nodiscard]] QString parentId() const;
};

/// Text of a USB version in BCD: 0x0320 gives "3.2".
[[nodiscard]] QString bcdVersion(quint16 value);
/// Text of an identifier: 0x46d gives "046d".
[[nodiscard]] QString hex4(quint16 value);
/// Name of a class code of the USB specification.
[[nodiscard]] QString usbClassName(quint8 classCode);

} // namespace usk
