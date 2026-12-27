#include "support/Fakes.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPainter>

#include <unistd.h>

namespace usk {

FakeCamera::FakeCamera(CameraInfo info) : m_info(std::move(info))
{
    if (::pipe(m_pipe) != 0) {
        qFatal("pipe");
    }
}

FakeCamera::~FakeCamera()
{
    ::close(m_pipe[0]);
    ::close(m_pipe[1]);
}

QList<CameraControl> FakeCamera::controls() const
{
    using Kind = CameraControl::Kind;
    CameraControl brightness{1, "Brightness", Kind::Integer, 0, 255, 1, 128, m_brightness};
    CameraControl automatic{2, "White Balance, Automatic", Kind::Boolean, 0, 1, 1, 1, 1};
    CameraControl line{
        3, "Power Line Frequency", Kind::Menu, 0, 2, 1, 1, 1, false, {{0, "Disabled"}, {1, "50 Hz"}, {2, "60 Hz"}}};
    return {brightness, automatic, line};
}

Status FakeCamera::setControl(quint32 id, int value)
{
    if (id == 1) {
        m_brightness = value;
    }
    return {};
}

Status FakeCamera::start(quint32, int width, int height, double)
{
    if (!m_running && ::write(m_pipe[1], "x", 1) != 1) { // Always ready: an image is available.
        return fail(ErrorCode::Io, "pipe");
    }
    m_running = true;
    m_size = {width, height};
    return {};
}

Result<QImage> FakeCamera::frame()
{
    if (!m_running) {
        return fail(ErrorCode::Io, "stopped");
    }
    QImage image(m_size, QImage::Format_RGB32);
    QPainter painter(&image);
    const QList<QColor> bars{Qt::white, Qt::yellow, Qt::cyan, Qt::green, Qt::magenta, Qt::red, Qt::blue};
    const int width = m_size.width() / 7 + 1;
    for (int i = 0; i < 7; ++i) {
        painter.fillRect(i * width, 0, width, m_size.height(), bars[i].darker(130));
    }
    return image;
}

Result<std::unique_ptr<ICamera>> FakeCameraProvider::open(const QString& node) const
{
    for (const auto& info : list) {
        if (info.node == node) {
            return std::make_unique<FakeCamera>(info);
        }
    }
    return fail(ErrorCode::NotFound, "no camera");
}

Drive sampleDrive(quint64 size)
{
    Drive drive;
    drive.disk = {"/dev/sdz", "sdz", "disk", size};
    Volume first{"/dev/sdz1", "sdz1",
                 "part",      size / 2,
                 1 << 20,     1,
                 "vfat",      "PUBLIC",
                 "1234-ABCD", "Microsoft basic data",
                 size / 6,    {"/media/user/PUBLIC"}};
    Volume second{"/dev/sdz2", "sdz2",        "part", size / 2 - (4 << 20), (1 << 20) + size / 2,
                  2,           "crypto_LUKS", {},     "0f1e2d3c",           "Linux LUKS"};
    drive.disk.children = {first, second};
    drive.vendor = "Kingston";
    drive.model = "DataTraveler 3.0";
    drive.transport = "usb";
    drive.partitionTable = "gpt";
    drive.removable = true;
    drive.identity = {"/dev/sdz", "3-2.1", "0951:1666", "60A44C413FAE", size, 42};
    return drive;
}

UsbInterface interface(int classCode, int subclass, int protocol, const QString& driver, int number)
{
    UsbInterface result;
    result.number = number;
    result.classCode = static_cast<quint8>(classCode);
    result.subclassCode = static_cast<quint8>(subclass);
    result.protocolCode = static_cast<quint8>(protocol);
    result.driver = driver;
    if (!driver.isEmpty()) {
        result.supportedDrivers = {driver};
    }
    return result;
}

UsbDevice device(const QString& id, quint16 vendor, quint16 product, const QString& name,
                 const QList<UsbInterface>& interfaces, double speed)
{
    UsbDevice result;
    result.id = id;
    result.bus = id.startsWith("usb") ? id.mid(3).toInt() : id.section('-', 0, 0).toInt();
    result.port = id.section('-', 1);
    result.vendorId = vendor;
    result.productId = product;
    result.product = name;
    result.interfaces = interfaces;
    result.speedMbps = speed;
    result.usbVersion = speed >= 5000 ? 0x0320 : 0x0200;
    result.deviceVersion = 0x0100;
    result.maxPowerMilliamps = 100;
    if (!interfaces.isEmpty() && interfaces.first().classCode == 9) {
        result.deviceClass = 9;
        result.portCount = 4;
        result.selfPowered = true;
    }
    DeviceClassifier::classify(result);
    return result;
}

QList<UsbDevice> sampleDevices()
{
    auto controller = device("usb3", 0x1d6b, 0x0002, "xHCI Host Controller", {interface(9, 0, 1, "hub")});
    controller.controllerDriver = "xhci_hcd";
    auto hub = device("3-2", 0x2109, 0x2817, "USB2.0 Hub", {interface(9, 0, 1, "hub")});
    auto drive = device("3-2.1", 0x0951, 0x1666, "DataTraveler 3.0", {interface(8, 6, 0x50, "usb-storage")});
    drive.manufacturer = "Kingston";
    drive.serial = "60A44C413FAE";
    drive.usbVersion = 0x0210;
    auto camera = device("3-2.2", 0x046d, 0x082d, "HD Pro Webcam C920",
                         {interface(14, 1, 0, "uvcvideo"), interface(1, 1, 0, "snd-usb-audio", 2)});
    camera.serial = "A1B2C3";
    return {controller,
            hub,
            drive,
            camera,
            device("3-2.3", 0x046d, 0xc31c, "Keyboard K120", {interface(3, 1, 1, "usbhid")}, 1.5),
            device("3-4", 0x0403, 0x6001, "FT232R USB UART", {interface(255, 255, 255, "ftdi_sio")}, 12),
            device("3-5", 0x04a9, 0x1909, "CanoScan LiDE 220", {interface(255, 0, 255, "")}),
            device("3-6", 0x18d1, 0x4ee7, "Pixel 8", {interface(6, 1, 1, ""), interface(255, 66, 1, "", 1)})};
}

QList<CameraInfo> sampleCameras()
{
    CameraInfo camera{"/dev/video7", "HD Pro Webcam C920", "uvcvideo", "usb-0000:00:14.0-2.2", "3-2.2"};
    camera.formats = {{0x47504a4d, "Motion-JPEG", true, {{1920, 1080, {30, 15}}, {1280, 720, {60, 30}}}},
                      {0x56595559, "YUYV 4:2:2", false, {{640, 480, {30}}, {320, 240, {30, 15}}}}};
    return {camera};
}

void writeFile(const QString& path, const QByteArray& content)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    ASSERT_TRUE(file.open(QIODevice::WriteOnly)) << path.toStdString();
    file.write(content);
}

} // namespace usk
