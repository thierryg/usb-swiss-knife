/// @file UsbDiagnostics.h
/// Detection of performance and power problems in the USB topology.
#pragma once

#include "core/common/Message.h"
#include "core/usb/UsbTypes.h"

namespace usk {

enum class Severity { Info, Warning, Critical };
[[nodiscard]] QString severityId(Severity severity);

/// One observation about a device or about the computer.
struct Finding
{
    QString id; ///< Stable identifier, such as "speed.degraded".
    Severity severity{Severity::Info};
    QString deviceId{}; ///< Empty when the finding concerns the computer.
    Message message{};
    Message advice{};
};

/// Verifies the speeds, the drivers and the power budgets.
[[nodiscard]] QList<Finding> diagnoseTopology(const QList<UsbDevice>& devices);

} // namespace usk
