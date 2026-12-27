#include "core/devices/HidReport.h"
#include "core/devices/Inspector.h"
#include "core/devices/Phones.h"
#include "core/devices/PrintScan.h"
#include "core/devices/SerialPort.h"
#include "support/Fakes.h"

#include <QElapsedTimer>

#include <pty.h>
#include <unistd.h>

using namespace usk;

TEST(InspectorTest, DescribesEveryKindOfDevice)
{
    FakeRunner runner;
    const auto registry = InspectorRegistry::createDefault(runner, {"/nonexistent", "/nonexistent"});
    for (const auto& item : sampleDevices()) {
        const auto report = registry.inspect(item);
        ASSERT_FALSE(report.isEmpty());
        const auto text = toPlainText(report);
        EXPECT_TRUE(text.contains(item.identifier())) << text.toStdString();
        EXPECT_FALSE(toJson(report).isEmpty());
    }
}

TEST(HidTest, RecognizesAKeyboardAndAMouse)
{
    const auto keyboard = parseHidDescriptor(QByteArray::fromHex("05010906a101c0"));
    ASSERT_EQ(keyboard.size(), 1);
    EXPECT_TRUE(keyboard[0].isKeyboard());
    const auto mouse = parseHidDescriptor(QByteArray::fromHex("05010902a1010901a100c0c0"));
    ASSERT_FALSE(mouse.isEmpty());
    EXPECT_FALSE(mouse[0].isKeyboard());
    for (int size = 0; size < 7; ++size) {
        (void)parseHidDescriptor(QByteArray::fromHex("05010906a101c0").left(size));
    }
    (void)parseHidDescriptor(QByteArray(50, '\xff'));
}

TEST(AndroidTest, ReadsTheList)
{
    const auto devices =
        AndroidBridge::parseDevices("* daemon started successfully\nList of devices attached\n"
                                    "8A1X0ABC  device usb:1-2 product:shiba model:Pixel_8 device:shiba transport_id:1\n"
                                    "XYZ       unauthorized usb:1-3 transport_id:2\n\n");
    ASSERT_EQ(devices.size(), 2);
    EXPECT_EQ(devices[0].model, "Pixel 8");
    EXPECT_EQ(devices[1].state, "unauthorized");
}

TEST(AndroidTest, DescribesATelephone)
{
    FakeRunner runner;
    runner.answer("adb -s S1 shell getprop", "[ro.product.model]: [Pixel 8]\n[ro.build.version.release]: [15]\n");
    const AndroidBridge bridge(runner);
    const auto report = bridge.describe("S1");
    ASSERT_TRUE(report) << why(report);
    EXPECT_TRUE(toPlainText(*report).contains("Pixel 8"));
    // The identifier comes from the device: it must not become an option or a command.
    EXPECT_FALSE(bridge.describe("-x"));
    EXPECT_FALSE(bridge.describe("a b;c"));
    EXPECT_FALSE(bridge.screenshot("$(id)"));
}

TEST(AppleTest, ReadsTheProperties)
{
    const auto info = AppleBridge::parseInfo("DeviceName: My iPhone\nProductVersion: 18.1\nEmpty:\n");
    EXPECT_EQ(info["DeviceName"], "My iPhone");
    FakeRunner runner;
    runner.answer("idevice_id", "00008120-001A\n");
    EXPECT_EQ(AppleBridge(runner).devices().value(), QStringList{"00008120-001A"});
    runner.setMissing({"idevice_id"});
    EXPECT_FALSE(AppleBridge(runner).devices());
}

TEST(PrinterTest, ReadsTheQueues)
{
    const auto queues = PrinterManager::parseQueues(
        "device for LaserJet: usb://HP/LaserJet?serial=1\ndevice for Office: ipp://10.0.0.1\n",
        "printer LaserJet is idle.  enabled since today\nprinter Office disabled since today -\n",
        "system default destination: LaserJet\n");
    ASSERT_EQ(queues.size(), 2);
    EXPECT_TRUE(queues[0].isUsb());
    EXPECT_TRUE(queues[0].isDefault);
    EXPECT_FALSE(queues[1].isUsb());
}

TEST(ScannerTest, ReadsTheOptions)
{
    const auto options = ScannerManager::parseOptions("    --mode Lineart|Gray|Color [Color]\n"
                                                      "    --resolution 75|150|300|600dpi [75]\n"
                                                      "    --source Flatbed|Automatic Document Feeder [Flatbed]\n");
    EXPECT_EQ(options.modes, (QStringList{"Lineart", "Gray", "Color"}));
    EXPECT_EQ(options.resolutions, (QList<int>{75, 150, 300, 600}));
    EXPECT_EQ(options.sources.size(), 2);
    const auto range = ScannerManager::parseOptions("    --resolution 50..1200dpi [300]\n");
    EXPECT_FALSE(range.resolutions.isEmpty());
    EXPECT_TRUE(ScannerManager::parseDevices("").isEmpty());
}

TEST(SerialPortTest, TalksThroughAPseudoTerminal)
{
    int master = -1;
    int slave = -1;
    char name[128]{};
    ASSERT_EQ(::openpty(&master, &slave, name, nullptr, nullptr), 0);
    SerialPort port;
    QByteArray received;
    QObject::connect(&port, &SerialPort::received, [&](const QByteArray& data) { received += data; });
    SerialSettings settings;
    settings.baudRate = 9600;
    const auto status = port.open(name, settings);
    ASSERT_TRUE(status) << why(status);
    ASSERT_EQ(::write(master, "hello", 5), 5);
    QElapsedTimer clock;
    clock.start();
    while (received.size() < 5 && clock.elapsed() < 3000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    EXPECT_EQ(received, "hello");
    ASSERT_TRUE(port.write("AT\r\n"));
    char answer[8]{};
    EXPECT_EQ(::read(master, answer, sizeof answer), 4);
    EXPECT_STREQ(answer, "AT\r\n"); // Raw mode: nothing is converted.
    port.close();
    EXPECT_FALSE(port.isOpen());
    ::close(slave);
    ::close(master);
    EXPECT_FALSE(port.open("/nonexistent", settings));
    EXPECT_FALSE(port.open("/dev/null", settings));
}
