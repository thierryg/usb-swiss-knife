#include "core/devices/HidReport.h"

namespace usk {

QString HidCollection::name() const
{
    if (usagePage == 0x01) {
        switch (usage) {
        case 0x01:
            return "Pointer";
        case 0x02:
            return "Mouse";
        case 0x04:
            return "Joystick";
        case 0x05:
            return "Game pad";
        case 0x06:
            return "Keyboard";
        case 0x07:
            return "Keypad";
        case 0x08:
            return "Multi-axis controller";
        case 0x80:
            return "System control";
        default:
            break;
        }
    }
    switch (usagePage) {
    case 0x0b:
        return "Telephony";
    case 0x0c:
        return "Consumer control (media keys)";
    case 0x0d:
        return "Digitizer or touch screen";
    case 0x0f:
        return "Force feedback";
    case 0x14:
        return "Alphanumeric display";
    case 0x84:
        return "Power device (UPS)";
    case 0x85:
        return "Battery system";
    case 0x8c:
        return "Bar code scanner";
    case 0x8d:
        return "Weighing device";
    case 0x8e:
        return "Magnetic stripe reader";
    case 0xf1d0:
        return "FIDO authenticator";
    default:
        break;
    }
    return QString(usagePage >= 0xff00 ? "Vendor specific (%1:%2)" : "Usage %1:%2")
        .arg(usagePage, 4, 16, QChar('0'))
        .arg(usage, 4, 16, QChar('0'));
}

QList<HidCollection> parseHidDescriptor(const QByteArray& data)
{
    QList<HidCollection> collections;
    quint16 page = 0;
    quint32 usage = 0;
    for (qsizetype i = 0; i < data.size();) {
        const auto prefix = static_cast<quint8>(data[i++]);
        if (prefix == 0xfe) { // Long item: size, tag, data.
            i += i < data.size() ? 2 + static_cast<quint8>(data[i]) : 1;
            continue;
        }
        const int size = (prefix & 3) == 3 ? 4 : prefix & 3;
        if (i + size > data.size()) {
            break;
        }
        quint32 value = 0;
        for (int byte = 0; byte < size; ++byte) {
            value |= static_cast<quint32>(static_cast<quint8>(data[i + byte])) << (8 * byte);
        }
        i += size;
        switch (prefix & 0xfc) {
        case 0x04:
            page = static_cast<quint16>(value);
            break;
        case 0x08: // A usage of 4 bytes contains its page.
            usage = size == 4 ? value : static_cast<quint32>(page) << 16 | value;
            break;
        case 0xa0:
            if (value == 1) { // Application collection.
                collections << HidCollection{static_cast<quint16>(usage >> 16), static_cast<quint16>(usage)};
            }
            usage = 0;
            break;
        case 0x80:
        case 0x90:
        case 0xb0:
        case 0xc0:
            usage = 0;
            break; // The usages only apply to the next main item.
        default:
            break;
        }
    }
    return collections;
}

} // namespace usk
