#include "core/usb/DescriptorParser.h"
#include "core/usb/DriverResolver.h"
#include "core/usb/UsbDiagnostics.h"
#include "support/Fakes.h"

#include <QDir>
#include <QFile>

using namespace usk;

namespace {

/// Descriptors of a keyboard: device, configuration, interface, HID, endpoint.
QByteArray keyboardDescriptors()
{
    return QByteArray::fromHex("12010002000000086d041cc3006401020001"
                               "09022200010100a032"
                               "090400000103010100"
                               "092110012101224100"
                               "0705810308000a");
}

} // namespace

TEST(DescriptorParserTest, ReadsAKeyboard)
{
    const auto tree = parseDescriptors(keyboardDescriptors());
    ASSERT_TRUE(tree) << why(tree);
    EXPECT_EQ(tree->vendorId, 0x046d);
    EXPECT_EQ(tree->productId, 0xc31c);
    EXPECT_EQ(tree->usbVersion, 0x0200);
    EXPECT_EQ(tree->maxPowerMilliamps, 100);
    EXPECT_FALSE(tree->selfPowered);
    ASSERT_EQ(tree->interfaces.size(), 1);
    EXPECT_EQ(tree->interfaces[0].classCode, 3);
    ASSERT_EQ(tree->interfaces[0].endpoints.size(), 1);
    EXPECT_TRUE(tree->interfaces[0].endpoints[0].isInput());
    EXPECT_EQ(tree->interfaces[0].endpoints[0].maxPacketSize, 8);
}

TEST(DescriptorParserTest, RefusesDamagedData)
{
    EXPECT_FALSE(parseDescriptors({}));
    EXPECT_FALSE(parseDescriptors("abc"));
    // A length of zero must not create an endless loop, and no cut may read outside of the data.
    const auto valid = keyboardDescriptors();
    for (int size = 0; size < valid.size(); ++size) {
        (void)parseDescriptors(valid.left(size));
    }
    (void)parseDescriptors(valid + QByteArray(4, '\0'));
}

struct KindCase
{
    const char* name;
    QList<UsbInterface> interfaces;
    DeviceKind kind;
};
class ClassifierTest : public ::testing::TestWithParam<KindCase>
{
};
TEST_P(ClassifierTest, RecognizesTheMainFunction)
{
    EXPECT_EQ(device("1-1", 0x1234, 0x5678, GetParam().name, GetParam().interfaces).kind, GetParam().kind);
}
INSTANTIATE_TEST_SUITE_P(
    Devices, ClassifierTest,
    ::testing::Values(
        KindCase{"Hub", {interface(9, 0, 0, "hub")}, DeviceKind::Hub},
        KindCase{"Drive", {interface(8, 6, 0x50, "usb-storage")}, DeviceKind::Storage},
        KindCase{"Camera", {interface(1, 1, 0, "snd-usb-audio"), interface(14, 1, 0, "uvcvideo")}, DeviceKind::Camera},
        KindCase{"Headset", {interface(1, 1, 0, "snd-usb-audio"), interface(3, 0, 0, "usbhid")}, DeviceKind::Audio},
        KindCase{"Keyboard", {interface(3, 1, 1, "usbhid")}, DeviceKind::Keyboard},
        KindCase{"Mouse", {interface(3, 1, 2, "usbhid")}, DeviceKind::Mouse},
        KindCase{"LaserJet", {interface(7, 1, 2, "usblp")}, DeviceKind::Printer},
        KindCase{"CanoScan", {interface(255, 0, 255, "")}, DeviceKind::Scanner},
        KindCase{"UART", {interface(255, 0, 0, "cp210x")}, DeviceKind::Serial},
        KindCase{"LAN", {interface(255, 255, 0, "r8152")}, DeviceKind::Network},
        KindCase{"Bluetooth", {interface(0xe0, 1, 1, "btusb")}, DeviceKind::Bluetooth},
        KindCase{"Reader", {interface(11, 0, 0, "")}, DeviceKind::SmartCard},
        KindCase{"Unknown", {interface(255, 1, 2, "")}, DeviceKind::Other}));

TEST(ClassifierTest, TelephonesAndControllers)
{
    const auto devices = sampleDevices();
    EXPECT_EQ(devices.last().kind, DeviceKind::AndroidPhone);
    EXPECT_EQ(devices.first().kind, DeviceKind::Controller);
    EXPECT_EQ(device("1-1", 0x05ac, 0x12a8, "iPhone", {interface(6, 1, 1, "")}).kind, DeviceKind::ApplePhone);
}

TEST(PortOrderTest, ComparesNumbers)
{
    EXPECT_TRUE(portOrder("3-2", "3-10"));
    EXPECT_TRUE(portOrder("3-2", "3-2.1"));
    EXPECT_TRUE(portOrder("3-2.9", "3-10.1"));
    EXPECT_TRUE(portOrder("usb3", "3-1"));
    EXPECT_FALSE(portOrder("3-2", "3-2"));
}

TEST(TreeTest, ShowsTheHierarchy)
{
    const auto text = formatTree(sampleDevices());
    const auto lines = text.split('\n', Qt::SkipEmptyParts);
    ASSERT_EQ(lines.size(), 8);
    EXPECT_TRUE(lines[0].startsWith("usb3 [1d6b:0002]"));
    EXPECT_TRUE(lines[1].startsWith("├── 3-2 ")) << text.toStdString();
    EXPECT_TRUE(lines[2].startsWith("│   ├── 3-2.1 "));
    EXPECT_TRUE(lines[4].startsWith("│   └── 3-2.3 "));
    EXPECT_TRUE(lines[7].startsWith("└── 3-6 "));
}

TEST(DriverResolverTest, FindsLoadableAndBuiltinDrivers)
{
    const QTemporaryDir directory;
    writeFile(directory.filePath("modules.alias"), "# comment\nalias pci:v* other\n"
                                                   "alias usb:v*p*d*dc*dsc*dp*ic08isc06ip62in* uas\n"
                                                   "alias usb:v046Dp*d*dc*dsc*dp*ic*isc*ip*in* logitech\n");
    writeFile(directory.filePath("modules.builtin.modinfo"),
              QByteArray("usb_storage.alias=usb:v*p*d*dc*dsc*dp*ic08isc06ip*in*") + '\0' + "usb_storage.license=GPL" +
                  '\0');
    const DriverResolver resolver(directory.path());
    EXPECT_EQ(resolver.modulesFor("usb:v0951p1666d0100dc00dsc00dp00ic08isc06ip62in00"),
              (QStringList{"uas", "usb_storage"}));
    EXPECT_EQ(resolver.modulesFor("usb:v046Dp0001d0100dc00dsc00dp00ic03isc00ip00in00"), QStringList{"logitech"});
    EXPECT_TRUE(resolver.modulesFor({}).isEmpty());
    EXPECT_TRUE(DriverResolver("/nonexistent").modulesFor("usb:v1").isEmpty());
}

TEST(UsbInventoryTest, ReadsSysfs)
{
    const QTemporaryDir root;
    const auto add = [&](const QString& id, const QMap<QString, QByteArray>& files) {
        for (auto it = files.cbegin(); it != files.cend(); ++it) {
            writeFile(root.path() + "/bus/usb/devices/" + id + '/' + it.key(), *it + '\n');
        }
    };
    add("usb1", {{"busnum", "1"},
                 {"devnum", "1"},
                 {"idVendor", "1d6b"},
                 {"idProduct", "0002"},
                 {"bDeviceClass", "09"},
                 {"speed", "480"},
                 {"maxchild", "12"},
                 {"product", "xHCI Host Controller"},
                 {"version", " 2.00"}});
    add("1-10", {{"busnum", "1"},
                 {"devnum", "4"},
                 {"devpath", "10"},
                 {"idVendor", "046d"},
                 {"idProduct", "c31c"},
                 {"bDeviceClass", "00"},
                 {"speed", "1.5"},
                 {"bMaxPower", "90mA"},
                 {"serial", "S1"},
                 {"version", " 1.10"}});
    add("1-2", {{"busnum", "1"},
                {"devnum", "5"},
                {"devpath", "2"},
                {"idVendor", "abcd"},
                {"idProduct", "0001"},
                {"speed", "480"}});
    writeFile(root.path() + "/ids", "046d  Logitech, Inc.\n\tc31c  Keyboard K120\n");
    const auto interfacePath = root.path() + "/bus/usb/devices/1-10:1.0/";
    writeFile(interfacePath + "bInterfaceClass", "03\n");
    writeFile(interfacePath + "bInterfaceSubClass", "01\n");
    writeFile(interfacePath + "bInterfaceProtocol", "01\n");
    writeFile(interfacePath + "bInterfaceNumber", "00\n");
    QDir().mkpath(root.path() + "/drivers/usbhid");
    QFile::link(root.path() + "/drivers/usbhid", interfacePath + "driver");
    QFile::link(interfacePath, root.path() + "/bus/usb/devices/1-10/1-10:1.0");

    const auto devices =
        SysfsUsbInventory(root.path(), UsbIds::loadFile(root.path() + "/ids"), "/nonexistent").devices();
    ASSERT_EQ(devices.size(), 3);
    EXPECT_EQ(devices[0].id, "usb1");
    EXPECT_EQ(devices[1].id, "1-2");
    const auto& keyboard = devices[2];
    EXPECT_EQ(keyboard.id, "1-10");
    EXPECT_EQ(keyboard.vendorName, "Logitech, Inc.");
    EXPECT_EQ(keyboard.maxPowerMilliamps, 90);
    EXPECT_EQ(keyboard.parentId(), "usb1");
    EXPECT_EQ(keyboard.node(), "/dev/bus/usb/001/004");
    ASSERT_EQ(keyboard.interfaces.size(), 1);
    EXPECT_EQ(keyboard.drivers(), QStringList{"usbhid"});
    EXPECT_EQ(keyboard.kind, DeviceKind::Keyboard);
    EXPECT_TRUE(SysfsUsbInventory("/nonexistent", {}, "/nonexistent").devices().isEmpty());
}

TEST(DiagnosticsTest, FindsTheProblems)
{
    auto devices = sampleDevices();
    const auto ids = [&] {
        QStringList list;
        for (const auto& finding : diagnoseTopology(devices)) {
            list << finding.id + '@' + finding.deviceId;
        }
        return list;
    };
    EXPECT_FALSE(ids().contains("driver.missing@3-2.3"));
    devices[4].interfaces[0].driver.clear();
    EXPECT_TRUE(ids().contains("driver.missing@3-2.3"));
    devices[1].selfPowered = false;
    devices[2].maxPowerMilliamps = 500;
    EXPECT_TRUE(ids().join(' ').contains("power.budget")) << ids().join(' ').toStdString();
    devices[4].authorized = false;
    EXPECT_TRUE(ids().contains("device.unauthorized@3-2.3"));
    devices[2].interfaces[0].supportedDrivers = {"uas", "usb-storage"};
    EXPECT_TRUE(ids().contains("storage.uasp@3-2.1"));
}
