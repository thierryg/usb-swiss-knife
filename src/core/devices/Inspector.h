/// @file Inspector.h
/// Specialized information for each kind of device.
#pragma once

#include "core/common/ProcessRunner.h"
#include "core/devices/DeviceReport.h"
#include "core/usb/UsbTypes.h"

#include <memory>
#include <vector>

namespace usk {

/// Directories of the pseudo file systems. The tests use temporary directories.
struct SystemPaths
{
    QString sysfs{"/sys"};
    QString dev{"/dev"};
};

/// Describes the devices of one kind (Strategy).
class IDeviceInspector
{
public:
    virtual ~IDeviceInspector() = default;
    [[nodiscard]] virtual bool supports(const UsbDevice& device) const = 0;
    /// Can take several seconds. Callers use a worker thread.
    [[nodiscard]] virtual DeviceReport inspect(const UsbDevice& device) const = 0;
};

/// Registry of the inspectors. A new kind of device needs a new class and one line in
/// createDefault(); nothing else changes.
class InspectorRegistry
{
public:
    [[nodiscard]] static InspectorRegistry createDefault(const IProcessRunner& runner, const SystemPaths& paths = {});

    void add(std::unique_ptr<IDeviceInspector> inspector);
    /// General information followed by the sections of every inspector that knows the device.
    [[nodiscard]] DeviceReport inspect(const UsbDevice& device) const;

private:
    std::vector<std::unique_ptr<IDeviceInspector>> m_inspectors;
};

/// Sections that every device has: identity, connection, interfaces.
[[nodiscard]] DeviceReport describeDevice(const UsbDevice& device);

} // namespace usk
