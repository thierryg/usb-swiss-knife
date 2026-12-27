/// @file DeviceClassifier.h
/// Deduces what a device is from its descriptors.
#pragma once

#include "core/usb/UsbTypes.h"

namespace usk {

/// Sets `kind` and `functions` of a device.
///
/// Chain of responsibility: an ordered table of rules, from the most to the least specific, is
/// applied to the interfaces. The first function found is the main one. A new kind of device
/// needs one more line in the table.
class DeviceClassifier
{
public:
    static void classify(UsbDevice& device);
    [[nodiscard]] static QList<DeviceKind> functionsOf(const UsbDevice& device);
};

} // namespace usk
