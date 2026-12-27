/// @file DescriptorParser.h
/// Decoding of the binary descriptors that a device sends to the host.
#pragma once

#include "core/common/Result.h"
#include "core/usb/UsbTypes.h"

namespace usk {

/// One descriptor, in the order of the transmission.
struct RawDescriptor
{
    int offset{0};
    quint8 type{0};
    QByteArray data{};

    [[nodiscard]] QString typeName() const;
};

/// Decoded content of the sysfs file "descriptors".
struct DescriptorTree
{
    quint16 usbVersion{0};
    quint16 vendorId{0};
    quint16 productId{0};
    quint16 deviceVersion{0};
    quint8 deviceClass{0};
    int configurationCount{0};
    int maxPowerMilliamps{0};
    bool selfPowered{false};
    QList<UsbInterface> interfaces{}; ///< Every alternate setting is listed.
    QList<RawDescriptor> descriptors{};
};

/// Parses untrusted bytes. The lengths announced by the device are always verified, because a
/// malicious device controls them.
[[nodiscard]] Result<DescriptorTree> parseDescriptors(const QByteArray& data);

} // namespace usk
