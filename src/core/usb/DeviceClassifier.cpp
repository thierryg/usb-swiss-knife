#include "core/usb/DeviceClassifier.h"

#include <algorithm>
#include <array>

namespace usk {
namespace {

constexpr quint16 APPLE = 0x05ac;

bool hasClass(const UsbDevice& device, int classCode, int subclass = -1, int protocol = -1)
{
    return std::ranges::any_of(device.interfaces, [=](const UsbInterface& i) {
        return i.classCode == classCode && (subclass < 0 || i.subclassCode == subclass) &&
               (protocol < 0 || i.protocolCode == protocol);
    });
}

bool hasDriver(const UsbDevice& device, std::initializer_list<const char*> names)
{
    return std::ranges::any_of(device.interfaces, [&](const UsbInterface& interface) {
        return std::ranges::any_of(names, [&](const char* name) { return interface.driver == name; });
    });
}

bool nameContains(const UsbDevice& device, std::initializer_list<const char*> words)
{
    const auto name = device.product + ' ' + device.productName;
    return std::ranges::any_of(words, [&](const char* word) { return name.contains(word, Qt::CaseInsensitive); });
}

/// Vendors of telephones, to separate their MTP interface from that of a photo camera.
bool isPhoneVendor(quint16 vendor)
{
    static constexpr std::array<quint16, 20> vendors{0x18d1, 0x04e8, 0x22b8, 0x2717, 0x12d1, 0x0fce, 0x1004,
                                                     0x0bb4, 0x2a70, 0x22d9, 0x2d95, 0x19d2, 0x0b05, 0x17ef,
                                                     0x2ae5, 0x0e8d, 0x2e04, 0x1bbb, 0x339b, 0x05c6};
    return std::ranges::find(vendors, vendor) != vendors.end();
}

struct Rule
{
    DeviceKind kind;
    bool (*matches)(const UsbDevice&);
};

constexpr std::array RULES{
    Rule{DeviceKind::Hub, [](const UsbDevice& d) { return d.isHub() || hasClass(d, 0x09); }},
    Rule{DeviceKind::Firmware,
         [](const UsbDevice& d) {
             return hasClass(d, 0xfe, 0x01, 0x02) || (d.vendorId == APPLE && d.productId == 0x1227);
         }},
    Rule{DeviceKind::ApplePhone,
         [](const UsbDevice& d) { return d.vendorId == APPLE && d.productId >= 0x1290 && d.productId <= 0x12af; }},
    Rule{DeviceKind::AndroidPhone,
         [](const UsbDevice& d) {
             return hasClass(d, 0xff, 0x42) ||
                    (isPhoneVendor(d.vendorId) && (hasClass(d, 0x06, 0x01) || nameContains(d, {"MTP", "Android"})));
         }},
    Rule{DeviceKind::Camera, [](const UsbDevice& d) { return hasClass(d, 0x0e); }},
    Rule{DeviceKind::Scanner,
         [](const UsbDevice& d) {
             return nameContains(d, {"scanner", "canoscan", "scanjet", "perfection"});
         }},
    Rule{DeviceKind::Printer, [](const UsbDevice& d) { return hasClass(d, 0x07); }},
    Rule{DeviceKind::Storage, [](const UsbDevice& d) { return hasClass(d, 0x08); }},
    Rule{DeviceKind::MediaDevice, [](const UsbDevice& d) { return hasClass(d, 0x06) || nameContains(d, {"MTP"}); }},
    Rule{DeviceKind::Bluetooth,
         [](const UsbDevice& d) { return hasClass(d, 0xe0, 0x01, 0x01) || hasDriver(d, {"btusb"}); }},
    Rule{DeviceKind::Network,
         [](const UsbDevice& d) {
             return hasClass(d, 0x02, 0x06) || hasClass(d, 0x02, 0x0d) || hasClass(d, 0x02, 0x0e) ||
                    hasClass(d, 0xe0, 0x01, 0x03) ||
                    hasDriver(d, {"r8152", "ax88179_178a", "asix", "cdc_ether", "cdc_ncm", "rndis_host", "cdc_mbim",
                                  "ath9k_htc", "rtl8xxxu", "mt76x2u", "mt7921u", "smsc95xx", "lan78xx"});
         }},
    Rule{DeviceKind::SecurityKey,
         [](const UsbDevice& d) {
             return d.vendorId == 0x1050 || nameContains(d, {"FIDO", "U2F", "Security Key"});
         }},
    Rule{DeviceKind::SmartCard, [](const UsbDevice& d) { return hasClass(d, 0x0b); }},
    Rule{DeviceKind::Serial,
         [](const UsbDevice& d) {
             return hasClass(d, 0x02, 0x02) || hasDriver(d, {"ftdi_sio", "cp210x", "ch341", "pl2303", "cdc_acm",
                                                             "option", "usbserial", "ch341-uart"});
         }},
    Rule{DeviceKind::Audio, [](const UsbDevice& d) { return hasClass(d, 0x01); }},
    Rule{DeviceKind::GameController,
         [](const UsbDevice& d) {
             return hasDriver(d, {"xpad"}) ||
                    (hasClass(d, 0x03) &&
                     nameContains(d, {"gamepad", "joystick", "controller", "dualsense", "dualshock"}));
         }},
    Rule{DeviceKind::Keyboard, [](const UsbDevice& d) { return hasClass(d, 0x03, 0x01, 0x01); }},
    Rule{DeviceKind::Mouse, [](const UsbDevice& d) { return hasClass(d, 0x03, 0x01, 0x02); }},
    Rule{DeviceKind::Input,
         [](const UsbDevice& d) {
             return hasClass(d, 0x03) && !hasClass(d, 0x03, 0x01, 0x01) && !hasClass(d, 0x03, 0x01, 0x02);
         }},
    Rule{DeviceKind::Billboard, [](const UsbDevice& d) { return d.deviceClass == 0x11 || hasClass(d, 0x11); }},
};

} // namespace

QList<DeviceKind> DeviceClassifier::functionsOf(const UsbDevice& device)
{
    QList<DeviceKind> functions;
    for (const auto& rule : RULES) {
        if (rule.matches(device)) {
            functions << rule.kind;
        }
    }
    return functions;
}

void DeviceClassifier::classify(UsbDevice& device)
{
    if (device.isRootHub()) {
        device.kind = DeviceKind::Controller;
        device.functions = {DeviceKind::Controller};
        return;
    }
    device.functions = functionsOf(device);
    device.kind = device.functions.isEmpty() ? DeviceKind::Other : device.functions.first();
}

} // namespace usk
