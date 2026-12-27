/// @file CameraTypes.h
/// Capabilities of a camera.
#pragma once

#include "core/common/Result.h"

#include <QImage>
#include <QList>
#include <QString>

#include <memory>

namespace usk {

/// A resolution with the frame rates that it supports.
struct FrameSize
{
    int width{0};
    int height{0};
    QList<double> rates{}; ///< Frames per second, the fastest first.

    [[nodiscard]] QString text() const { return QString("%1 × %2").arg(width).arg(height); }
};

struct PixelFormat
{
    quint32 fourcc{0};
    QString description{};
    bool compressed{false};
    QList<FrameSize> sizes{};

    [[nodiscard]] QString code() const; ///< "MJPG", "YUYV"...
    /// True when the preview can display the format.
    [[nodiscard]] bool isPreviewable() const;
};

/// An adjustable parameter, such as the brightness.
struct CameraControl
{
    enum class Kind { Integer, Boolean, Menu };
    struct MenuItem
    {
        int value{0};
        QString text{};
    };
    quint32 id{0};
    QString name{};
    Kind kind{Kind::Integer};
    int minimum{0};
    int maximum{0};
    int step{1};
    int defaultValue{0};
    int value{0};
    bool inactive{false}; ///< Another control, usually an automatic mode, has priority.
    QList<MenuItem> items{};
};

/// A capture node such as /dev/video0.
struct CameraInfo
{
    QString node;
    QString name{};
    QString driver{};
    QString bus{};
    QString usbId{};
    QList<PixelFormat> formats{};
};

/// A camera that is open. The tests and the screenshots use a simulation.
class ICamera
{
public:
    virtual ~ICamera() = default;

    [[nodiscard]] virtual const CameraInfo& info() const = 0;
    [[nodiscard]] virtual QList<CameraControl> controls() const = 0;
    [[nodiscard]] virtual Status setControl(quint32 id, int value) = 0;
    [[nodiscard]] virtual Status start(quint32 fourcc, int width, int height, double rate) = 0;
    virtual void stop() = 0;
    /// Descriptor that is readable when a frame is ready, or -1.
    [[nodiscard]] virtual int descriptor() const = 0;
    /// Returns the next frame. The image is null when the frame is damaged or not ready yet.
    [[nodiscard]] virtual Result<QImage> frame() = 0;
};

/// Factory of cameras.
class ICameraProvider
{
public:
    virtual ~ICameraProvider() = default;
    [[nodiscard]] virtual QList<CameraInfo> cameras() const = 0;
    [[nodiscard]] virtual Result<std::unique_ptr<ICamera>> open(const QString& node) const = 0;
};

/// Converts a frame of the camera into an image. Damaged data gives a null image.
[[nodiscard]] QImage decodeFrame(const uchar* data, qsizetype size, quint32 fourcc, int width, int height,
                                 int bytesPerLine);

} // namespace usk
