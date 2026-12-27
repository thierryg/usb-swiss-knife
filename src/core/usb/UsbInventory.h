/// @file UsbInventory.h
/// List of the connected devices.
#pragma once

#include "core/usb/DriverResolver.h"
#include "core/usb/UsbIds.h"
#include "core/usb/UsbTypes.h"

#include <optional>

namespace usk {

/// Port that returns the connected devices. Tests and screenshots use a simulated one.
class IUsbInventory
{
public:
    virtual ~IUsbInventory() = default;
    /// Controllers first, then every device in the order of the wiring.
    [[nodiscard]] virtual QList<UsbDevice> devices() const = 0;
};

/// Reads /sys/bus/usb/devices. No privilege is needed and no request is sent to the devices.
class SysfsUsbInventory final : public IUsbInventory
{
public:
    explicit SysfsUsbInventory(QString sysfsRoot = "/sys", UsbIds ids = UsbIds::loadSystem(),
                               QString modulesDirectory = {});

    [[nodiscard]] QList<UsbDevice> devices() const override;

private:
    [[nodiscard]] UsbDevice readDevice(const QString& id) const;
    [[nodiscard]] UsbInterface readInterface(const QString& path) const;

    QString m_root;
    UsbIds m_ids;
    std::unique_ptr<DriverResolver> m_drivers;
};

[[nodiscard]] std::optional<UsbDevice> findDevice(const QList<UsbDevice>& devices, const QString& id);

/// Order of the wiring: "3-2" is before "3-2.1", and "3-2" is before "3-10".
[[nodiscard]] bool portOrder(const QString& left, const QString& right);

/// Tree in text form, like "lsusb -t" with more information.
[[nodiscard]] QString formatTree(const QList<UsbDevice>& devices);

} // namespace usk
