/// @file V4l2Camera.h
/// Access to the cameras with the Video4Linux2 interface of the kernel.
#pragma once

#include "core/common/FileSystem.h"
#include "core/media/CameraTypes.h"

#include <vector>

namespace usk {

class V4l2Camera final : public ICamera
{
public:
    [[nodiscard]] static Result<std::unique_ptr<ICamera>> open(const QString& node);
    ~V4l2Camera() override;

    [[nodiscard]] const CameraInfo& info() const override { return m_info; }
    [[nodiscard]] QList<CameraControl> controls() const override;
    [[nodiscard]] Status setControl(quint32 id, int value) override;
    [[nodiscard]] Status start(quint32 fourcc, int width, int height, double rate) override;
    void stop() override;
    [[nodiscard]] int descriptor() const override { return m_file.get(); }
    [[nodiscard]] Result<QImage> frame() override;

private:
    struct Buffer
    {
        void* data{nullptr};
        size_t size{0};
    };
    V4l2Camera() = default;
    [[nodiscard]] QList<PixelFormat> readFormats() const;
    [[nodiscard]] QList<FrameSize> readSizes(quint32 fourcc) const;
    [[nodiscard]] QList<double> readRates(quint32 fourcc, int width, int height) const;
    int control(unsigned long request, void* argument) const;

    FileDescriptor m_file;
    CameraInfo m_info;
    std::vector<Buffer> m_buffers;
    bool m_streaming{false};
    quint32 m_fourcc{0};
    int m_width{0};
    int m_height{0};
    int m_bytesPerLine{0};
};

/// Lists the capture nodes of sysfs.
class V4l2Provider final : public ICameraProvider
{
public:
    explicit V4l2Provider(QString sysfsRoot = "/sys") : m_sysfs(std::move(sysfsRoot)) {}
    [[nodiscard]] QList<CameraInfo> cameras() const override;
    [[nodiscard]] Result<std::unique_ptr<ICamera>> open(const QString& node) const override;

private:
    QString m_sysfs;
};

/// Identifier of the USB device that contains a node of sysfs, or an empty string.
[[nodiscard]] QString usbAncestor(const QString& sysfsPath);

} // namespace usk
