#include "core/media/V4l2Camera.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>
#include <cerrno>

#include <fcntl.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

namespace usk {
namespace {

QString toText(const __u8* text, size_t size)
{
    const auto* characters = reinterpret_cast<const char*>(text);
    return QString::fromUtf8(characters, static_cast<int>(qstrnlen(characters, size))).trimmed();
}

/// Usual sizes, for a driver that accepts any size in an interval.
QList<FrameSize> usualSizes(const v4l2_frmsize_stepwise& limits)
{
    QList<FrameSize> sizes;
    for (const auto& [width, height] :
         {std::pair{320u, 240u}, {640u, 480u}, {1280u, 720u}, {1920u, 1080u}, {3840u, 2160u}}) {
        if (width >= limits.min_width && width <= limits.max_width && height >= limits.min_height &&
            height <= limits.max_height) {
            sizes << FrameSize{static_cast<int>(width), static_cast<int>(height)};
        }
    }
    return sizes;
}

} // namespace

QString usbAncestor(const QString& sysfsPath)
{
    static const QRegularExpression pattern(R"(/(\d+-\d+(?:\.\d+)*)/\d+-[\d.]+:\d+\.\d+(/|$))");
    return pattern.match(QFileInfo(sysfsPath).canonicalFilePath()).captured(1);
}

int V4l2Camera::control(unsigned long request, void* argument) const
{
    int result = 0;
    do {
        result = ::ioctl(m_file.get(), request, argument);
    } while (result < 0 && errno == EINTR);
    return result;
}

Result<std::unique_ptr<ICamera>> V4l2Camera::open(const QString& node)
{
    std::unique_ptr<V4l2Camera> camera(new V4l2Camera);
    camera->m_file = FileDescriptor(::open(QFile::encodeName(node).constData(), O_RDWR | O_NONBLOCK | O_CLOEXEC));
    if (!camera->m_file.isValid()) {
        return failErrno({USK_TEXT("Cannot open the camera %1."), {node}});
    }
    v4l2_capability capability{};
    if (camera->control(VIDIOC_QUERYCAP, &capability) != 0) {
        return failErrno({USK_TEXT("Cannot open the camera %1."), {node}});
    }
    const auto flags =
        capability.capabilities & V4L2_CAP_DEVICE_CAPS ? capability.device_caps : capability.capabilities;
    // A webcam also has a node for metadata, which does not give images.
    if ((flags & V4L2_CAP_VIDEO_CAPTURE) == 0 || (flags & V4L2_CAP_STREAMING) == 0) {
        return fail(ErrorCode::InvalidArgument, {USK_TEXT("%1 does not capture images."), {node}});
    }
    auto& info = camera->m_info;
    info.node = node;
    info.name = toText(capability.card, sizeof(capability.card));
    info.driver = toText(capability.driver, sizeof(capability.driver));
    info.bus = toText(capability.bus_info, sizeof(capability.bus_info));
    info.formats = camera->readFormats();
    return camera;
}

V4l2Camera::~V4l2Camera()
{
    stop();
}

QList<PixelFormat> V4l2Camera::readFormats() const
{
    QList<PixelFormat> formats;
    v4l2_fmtdesc description{};
    description.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    for (; description.index < 64 && control(VIDIOC_ENUM_FMT, &description) == 0; ++description.index) {
        formats << PixelFormat{description.pixelformat,
                               toText(description.description, sizeof(description.description)),
                               (description.flags & V4L2_FMT_FLAG_COMPRESSED) != 0, readSizes(description.pixelformat)};
    }
    return formats;
}

QList<FrameSize> V4l2Camera::readSizes(quint32 fourcc) const
{
    QList<FrameSize> sizes;
    v4l2_frmsizeenum item{};
    item.pixel_format = fourcc;
    for (; item.index < 256 && control(VIDIOC_ENUM_FRAMESIZES, &item) == 0; ++item.index) {
        if (item.type != V4L2_FRMSIZE_TYPE_DISCRETE) {
            sizes = usualSizes(item.stepwise);
            break;
        }
        sizes << FrameSize{static_cast<int>(item.discrete.width), static_cast<int>(item.discrete.height)};
    }
    for (auto& size : sizes) {
        size.rates = readRates(fourcc, size.width, size.height);
    }
    return sizes;
}

QList<double> V4l2Camera::readRates(quint32 fourcc, int width, int height) const
{
    QList<double> rates;
    const auto add = [&rates](const v4l2_fract& interval) {
        if (interval.numerator != 0) {
            rates << static_cast<double>(interval.denominator) / interval.numerator;
        }
    };
    v4l2_frmivalenum item{};
    item.pixel_format = fourcc;
    item.width = static_cast<__u32>(width);
    item.height = static_cast<__u32>(height);
    for (; item.index < 64 && control(VIDIOC_ENUM_FRAMEINTERVALS, &item) == 0; ++item.index) {
        if (item.type != V4L2_FRMIVAL_TYPE_DISCRETE) {
            add(item.stepwise.min); // The shortest interval is the highest rate.
            break;
        }
        add(item.discrete);
    }
    std::ranges::sort(rates, std::greater{});
    return rates;
}

QList<CameraControl> V4l2Camera::controls() const
{
    QList<CameraControl> list;
    v4l2_queryctrl query{};
    query.id = V4L2_CTRL_FLAG_NEXT_CTRL;
    for (int count = 0; count < 256 && control(VIDIOC_QUERYCTRL, &query) == 0;
         ++count, query.id |= V4L2_CTRL_FLAG_NEXT_CTRL) {
        const bool usable =
            (query.flags & (V4L2_CTRL_FLAG_DISABLED | V4L2_CTRL_FLAG_READ_ONLY | V4L2_CTRL_FLAG_WRITE_ONLY)) == 0;
        CameraControl item{query.id, toText(query.name, sizeof(query.name))};
        switch (query.type) {
        case V4L2_CTRL_TYPE_INTEGER:
            item.kind = CameraControl::Kind::Integer;
            break;
        case V4L2_CTRL_TYPE_BOOLEAN:
            item.kind = CameraControl::Kind::Boolean;
            break;
        case V4L2_CTRL_TYPE_MENU:
            item.kind = CameraControl::Kind::Menu;
            break;
        default:
            continue;
        }
        v4l2_control current{query.id, 0};
        if (!usable || control(VIDIOC_G_CTRL, &current) != 0) {
            continue;
        }
        item.minimum = query.minimum;
        item.maximum = query.maximum;
        item.step = std::max(1, query.step);
        item.defaultValue = query.default_value;
        item.value = current.value;
        item.inactive = (query.flags & V4L2_CTRL_FLAG_INACTIVE) != 0;
        if (item.kind == CameraControl::Kind::Menu) {
            for (int i = std::max(0, item.minimum); i <= std::min(item.maximum, 255); ++i) {
                v4l2_querymenu menu{};
                menu.id = query.id;
                menu.index = static_cast<__u32>(i);
                if (control(VIDIOC_QUERYMENU, &menu) == 0) {
                    item.items << CameraControl::MenuItem{i, toText(menu.name, sizeof(menu.name))};
                }
            }
        }
        list << item;
    }
    return list;
}

Status V4l2Camera::setControl(quint32 id, int value)
{
    v4l2_control request{id, value};
    if (control(VIDIOC_S_CTRL, &request) != 0) {
        return failErrno(USK_TEXT("The camera refused the new value."));
    }
    return {};
}

Status V4l2Camera::start(quint32 fourcc, int width, int height, double rate)
{
    stop();
    v4l2_format format{};
    format.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    format.fmt.pix.width = static_cast<__u32>(width);
    format.fmt.pix.height = static_cast<__u32>(height);
    format.fmt.pix.pixelformat = fourcc;
    format.fmt.pix.field = V4L2_FIELD_ANY;
    if (control(VIDIOC_S_FMT, &format) != 0) {
        return failErrno(errno == EBUSY ? USK_TEXT("Another program uses the camera.")
                                        : USK_TEXT("The camera refused this format."));
    }
    // The driver may have chosen the nearest values.
    m_fourcc = format.fmt.pix.pixelformat;
    m_width = static_cast<int>(format.fmt.pix.width);
    m_height = static_cast<int>(format.fmt.pix.height);
    m_bytesPerLine = static_cast<int>(format.fmt.pix.bytesperline);
    if (rate > 0) {
        v4l2_streamparm parameters{};
        parameters.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        parameters.parm.capture.timeperframe = {1000, static_cast<__u32>(rate * 1000)};
        control(VIDIOC_S_PARM, &parameters); // Optional: some drivers have a fixed rate.
    }

    v4l2_requestbuffers request{};
    request.count = 4;
    request.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    request.memory = V4L2_MEMORY_MMAP;
    if (control(VIDIOC_REQBUFS, &request) != 0) {
        return failErrno(USK_TEXT("Another program uses the camera."));
    }
    for (__u32 i = 0; i < request.count; ++i) {
        v4l2_buffer buffer{};
        buffer.type = request.type;
        buffer.memory = request.memory;
        buffer.index = i;
        void* data = MAP_FAILED;
        if (control(VIDIOC_QUERYBUF, &buffer) == 0) {
            data = ::mmap(nullptr, buffer.length, PROT_READ | PROT_WRITE, MAP_SHARED, m_file.get(), buffer.m.offset);
        }
        if (data == MAP_FAILED || control(VIDIOC_QBUF, &buffer) != 0) {
            auto error = failErrno(USK_TEXT("The camera could not start."));
            if (data != MAP_FAILED) {
                ::munmap(data, buffer.length);
            }
            stop();
            return error;
        }
        m_buffers.push_back({data, buffer.length});
    }
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (control(VIDIOC_STREAMON, &type) != 0) {
        // ENOSPC: the USB bus has no bandwidth left for this camera.
        auto error = failErrno(errno == ENOSPC ? USK_TEXT("The USB bus does not have enough bandwidth for this format.")
                                               : USK_TEXT("The camera could not start."));
        stop();
        return error;
    }
    m_streaming = true;
    return {};
}

void V4l2Camera::stop()
{
    if (m_streaming) {
        int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        control(VIDIOC_STREAMOFF, &type);
        m_streaming = false;
    }
    if (m_buffers.empty()) {
        return;
    }
    for (const auto& buffer : m_buffers) {
        ::munmap(buffer.data, buffer.size);
    }
    m_buffers.clear();
    v4l2_requestbuffers request{};
    request.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    request.memory = V4L2_MEMORY_MMAP;
    control(VIDIOC_REQBUFS, &request);
}

Result<QImage> V4l2Camera::frame()
{
    if (!m_streaming) {
        return QImage();
    }
    v4l2_buffer buffer{};
    buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buffer.memory = V4L2_MEMORY_MMAP;
    if (control(VIDIOC_DQBUF, &buffer) != 0) {
        if (errno == EAGAIN) {
            return QImage();
        }
        return failErrno(USK_TEXT("The camera does not send images any more."));
    }
    QImage image;
    if ((buffer.flags & V4L2_BUF_FLAG_ERROR) == 0 && buffer.index < m_buffers.size()) {
        const auto& memory = m_buffers[buffer.index];
        image = decodeFrame(static_cast<const uchar*>(memory.data),
                            static_cast<qsizetype>(std::min<size_t>(buffer.bytesused, memory.size)), m_fourcc, m_width,
                            m_height, m_bytesPerLine);
    }
    control(VIDIOC_QBUF, &buffer);
    return image;
}

QList<CameraInfo> V4l2Provider::cameras() const
{
    QList<CameraInfo> cameras;
    const QString directory = m_sysfs + "/class/video4linux";
    auto names = QDir(directory).entryList({"video*"}, QDir::Dirs | QDir::NoDotAndDotDot);
    std::ranges::sort(names, {}, [](const QString& name) { return name.mid(5).toInt(); });
    for (const auto& name : names) {
        if (const auto camera = V4l2Camera::open("/dev/" + name)) {
            auto info = (*camera)->info();
            info.usbId = usbAncestor(directory + '/' + name + "/device");
            cameras << info;
        }
    }
    return cameras;
}

Result<std::unique_ptr<ICamera>> V4l2Provider::open(const QString& node) const
{
    return V4l2Camera::open(node);
}

} // namespace usk
