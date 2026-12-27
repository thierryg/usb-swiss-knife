#include "core/usb/DescriptorParser.h"

namespace usk {
namespace {

constexpr quint8 DEVICE = 0x01;
constexpr quint8 CONFIGURATION = 0x02;
constexpr quint8 INTERFACE = 0x04;
constexpr quint8 ENDPOINT = 0x05;
constexpr int DEVICE_LENGTH = 18;

quint8 byteAt(const QByteArray& data, int index)
{
    return static_cast<quint8>(data[index]);
}

quint16 wordAt(const QByteArray& data, int index)
{
    return static_cast<quint16>(byteAt(data, index) | byteAt(data, index + 1) << 8);
}

} // namespace

QString RawDescriptor::typeName() const
{
    switch (type) {
    case DEVICE:
        return "Device";
    case CONFIGURATION:
        return "Configuration";
    case 0x03:
        return "String";
    case INTERFACE:
        return "Interface";
    case ENDPOINT:
        return "Endpoint";
    case 0x0b:
        return "Interface Association";
    case 0x0f:
        return "BOS";
    case 0x21:
        return "HID / Functional";
    case 0x24:
        return "Class-Specific Interface";
    case 0x25:
        return "Class-Specific Endpoint";
    case 0x29:
    case 0x2a:
        return "Hub";
    case 0x30:
        return "SuperSpeed Endpoint Companion";
    case 0x31:
        return "SuperSpeedPlus Endpoint Companion";
    default:
        return QString("Type 0x%1").arg(type, 2, 16, QChar('0'));
    }
}

Result<DescriptorTree> parseDescriptors(const QByteArray& data)
{
    if (data.size() < DEVICE_LENGTH || byteAt(data, 0) < DEVICE_LENGTH || byteAt(data, 1) != DEVICE) {
        return fail(ErrorCode::Format, USK_TEXT("The USB descriptors of the device are malformed."));
    }
    DescriptorTree tree;
    tree.usbVersion = wordAt(data, 2);
    tree.deviceClass = byteAt(data, 4);
    tree.vendorId = wordAt(data, 8);
    tree.productId = wordAt(data, 10);
    tree.deviceVersion = wordAt(data, 12);
    tree.configurationCount = byteAt(data, 17);

    bool firstConfiguration = true;
    for (int offset = 0; offset + 2 <= data.size();) {
        const int length = byteAt(data, offset);
        if (length < 2 || offset + length > data.size()) {
            return fail(ErrorCode::Format, USK_TEXT("The USB descriptors of the device are malformed."),
                        QString("Invalid length %1 at offset %2").arg(length).arg(offset));
        }
        const RawDescriptor item{offset, byteAt(data, offset + 1), data.mid(offset, length)};
        const auto& bytes = item.data;
        if (item.type == CONFIGURATION && length >= 9) {
            if (firstConfiguration) {
                // The unit of bMaxPower is 2 mA, or 8 mA for SuperSpeed devices.
                tree.maxPowerMilliamps = byteAt(bytes, 8) * (tree.usbVersion >= 0x0300 ? 8 : 2);
                tree.selfPowered = (byteAt(bytes, 7) & 0x40) != 0;
                firstConfiguration = false;
            }
        } else if (item.type == INTERFACE && length >= 9) {
            UsbInterface interface;
            interface.number = byteAt(bytes, 2);
            interface.alternateSetting = byteAt(bytes, 3);
            interface.classCode = byteAt(bytes, 5);
            interface.subclassCode = byteAt(bytes, 6);
            interface.protocolCode = byteAt(bytes, 7);
            tree.interfaces << interface;
        } else if (item.type == ENDPOINT && length >= 7 && !tree.interfaces.isEmpty()) {
            tree.interfaces.last().endpoints
                << UsbEndpoint{byteAt(bytes, 2), byteAt(bytes, 3), wordAt(bytes, 4), byteAt(bytes, 6)};
        }
        tree.descriptors << item;
        offset += length;
    }
    return tree;
}

} // namespace usk
