#include "core/usb/UsbDiagnostics.h"

#include <algorithm>

namespace usk {
namespace {

/// Highest speed that the device announces. USB 2.1 devices are billboards or SuperSpeed devices
/// that work at a reduced speed.
bool isDegradedSuperSpeed(const UsbDevice& device)
{
    return device.speedMbps >= 100 && device.speedMbps <= 480 && device.usbVersion == 0x0210 && !device.isHub() &&
           device.has(DeviceKind::Storage);
}

void checkPower(const QList<UsbDevice>& devices, const UsbDevice& hub, QList<Finding>& findings)
{
    if (!hub.isHub() || hub.isRootHub() || hub.selfPowered) {
        return;
    }
    int demand = 0;
    for (const auto& device : devices) {
        if (device.parentId() == hub.id && !device.selfPowered) {
            demand += device.maxPowerMilliamps;
        }
    }
    // A hub powered by the bus receives 500 mA (900 mA in USB 3) and keeps 100 mA for itself.
    const int budget = hub.speedMbps >= 5000 ? 800 : 400;
    if (demand > budget) {
        findings << Finding{"power.budget",
                            Severity::Warning,
                            hub.id,
                            {USK_TEXT("The devices behind this hub can request %1 mA, and the hub "
                                      "can provide %2 mA."),
                             {QString::number(demand), QString::number(budget)}},
                            USK_TEXT("Use a hub with its own power supply, or connect the devices "
                                     "directly to the computer.")};
    }
}

} // namespace

QString severityId(Severity severity)
{
    switch (severity) {
    case Severity::Critical:
        return "critical";
    case Severity::Warning:
        return "warning";
    case Severity::Info:
        break;
    }
    return "info";
}

QList<Finding> diagnoseTopology(const QList<UsbDevice>& devices)
{
    QList<Finding> findings;
    for (const auto& device : devices) {
        checkPower(devices, device, findings);
        if (device.isRootHub()) {
            continue;
        }
        if (isDegradedSuperSpeed(device)) {
            findings << Finding{"speed.degraded", Severity::Warning, device.id,
                                USK_TEXT("This USB 3 device works at the speed of USB 2."),
                                USK_TEXT("Use a USB 3 port and a USB 3 cable, without a USB 2 hub in between.")};
        }
        if (!device.authorized) {
            findings << Finding{"device.unauthorized", Severity::Info, device.id,
                                USK_TEXT("The kernel does not authorize this device."),
                                USK_TEXT("Accept it with USBGuard if you trust it.")};
            continue;
        }
        for (const auto& interface : device.interfaces) {
            // Programs drive these classes directly, so the absence of a driver is normal.
            const bool userSpace = interface.classCode == 0xff || interface.classCode == 0xfe ||
                                   interface.classCode == 0x0b || interface.classCode == 0x06 ||
                                   interface.classCode == 0x11 || interface.classCode == 0xdc ||
                                   interface.classCode == 0x07;
            if (interface.driver.isEmpty() && !userSpace && interface.alternateSetting == 0) {
                findings << Finding{
                    "driver.missing",
                    Severity::Warning,
                    device.id,
                    {USK_TEXT("Interface %1 (%2) has no driver."),
                     {QString::number(interface.number), interface.className()}},
                    interface.supportedDrivers.isEmpty()
                        ? Message(USK_TEXT("The installed kernel does not support it."))
                        : Message(USK_TEXT("These modules support it: %1"), {interface.supportedDrivers.join(", ")})};
            }
        }
        const bool legacyStorage = std::ranges::any_of(device.interfaces, [](const auto& i) {
            return i.classCode == 0x08 && i.driver == "usb-storage" && i.supportedDrivers.contains("uas");
        });
        if (legacyStorage) {
            findings << Finding{"storage.uasp", Severity::Info, device.id,
                                USK_TEXT("The device supports UASP but uses the older protocol BOT."),
                                USK_TEXT("The kernel may have disabled UASP because of a known "
                                         "defect of this device.")};
        }
        const int depth = static_cast<int>(device.port.count(u'.'));
        if (depth >= 5) {
            findings << Finding{"topology.depth",
                                Severity::Warning,
                                device.id,
                                {USK_TEXT("The device is behind %1 hubs, the limit of the USB specification."),
                                 {QString::number(depth)}},
                                USK_TEXT("Connect it closer to the computer.")};
        }
    }
    return findings;
}

} // namespace usk
