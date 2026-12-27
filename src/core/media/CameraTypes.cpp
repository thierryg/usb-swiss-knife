#include "core/media/CameraTypes.h"

#include <algorithm>
#include <array>

#include <linux/videodev2.h>

namespace usk {
namespace {

/// Color conversion of ITU-R BT.601 with integers.
QRgb toRgb(int y, int u, int v)
{
    const int c = 298 * (y - 16) + 128;
    const int d = u - 128;
    const int e = v - 128;
    return qRgb(std::clamp((c + 409 * e) >> 8, 0, 255), std::clamp((c - 100 * d - 208 * e) >> 8, 0, 255),
                std::clamp((c + 516 * d) >> 8, 0, 255));
}

QImage decodeYuv422(const uchar* data, int width, int height, int stride, bool lumaFirst)
{
    QImage image(width, height, QImage::Format_RGB32);
    const int luma = lumaFirst ? 0 : 1;
    const int chroma = lumaFirst ? 1 : 0;
    for (int row = 0; row < height; ++row) {
        const uchar* line = data + static_cast<qsizetype>(row) * stride;
        auto* output = reinterpret_cast<QRgb*>(image.scanLine(row));
        for (int x = 0; x + 1 < width; x += 2, line += 4) {
            const int u = line[chroma];
            const int v = line[chroma + 2];
            output[x] = toRgb(line[luma], u, v);
            output[x + 1] = toRgb(line[luma + 2], u, v);
        }
    }
    return image;
}

QImage decodeNv12(const uchar* data, int width, int height, int stride)
{
    QImage image(width, height, QImage::Format_RGB32);
    const uchar* chroma = data + static_cast<qsizetype>(stride) * height;
    for (int row = 0; row < height; ++row) {
        const uchar* line = data + static_cast<qsizetype>(row) * stride;
        const uchar* colors = chroma + static_cast<qsizetype>(row / 2) * stride;
        auto* output = reinterpret_cast<QRgb*>(image.scanLine(row));
        for (int x = 0; x < width; ++x) {
            output[x] = toRgb(line[x], colors[x & ~1], colors[(x & ~1) + 1]);
        }
    }
    return image;
}

} // namespace

QString PixelFormat::code() const
{
    QString text;
    for (int shift = 0; shift < 32; shift += 8) {
        const char letter = static_cast<char>(fourcc >> shift & 0x7f);
        text += letter > ' ' ? QChar(letter) : QChar(' ');
    }
    return text.trimmed();
}

bool PixelFormat::isPreviewable() const
{
    static constexpr std::array supported{V4L2_PIX_FMT_MJPEG, V4L2_PIX_FMT_JPEG, V4L2_PIX_FMT_YUYV,
                                          V4L2_PIX_FMT_UYVY,  V4L2_PIX_FMT_NV12, V4L2_PIX_FMT_RGB24,
                                          V4L2_PIX_FMT_BGR24, V4L2_PIX_FMT_GREY};
    return std::ranges::find(supported, fourcc) != supported.end();
}

QImage decodeFrame(const uchar* data, qsizetype size, quint32 fourcc, int width, int height, int bytesPerLine)
{
    if (data == nullptr || width <= 0 || height <= 0 || width > 16384 || height > 16384) {
        return {};
    }
    // The size of the buffer comes from the driver and is verified before each access.
    const auto accepts = [&](int minimumStride, int lines) {
        bytesPerLine = std::max(bytesPerLine, minimumStride);
        return size >= static_cast<qsizetype>(bytesPerLine) * lines;
    };
    switch (fourcc) {
    case V4L2_PIX_FMT_MJPEG:
    case V4L2_PIX_FMT_JPEG:
        return QImage::fromData(data, static_cast<int>(size), "JPG");
    case V4L2_PIX_FMT_YUYV:
    case V4L2_PIX_FMT_UYVY:
        return accepts(width * 2, height) ? decodeYuv422(data, width, height, bytesPerLine, fourcc == V4L2_PIX_FMT_YUYV)
                                          : QImage();
    case V4L2_PIX_FMT_NV12:
        return accepts(width, height + (height + 1) / 2) ? decodeNv12(data, width, height, bytesPerLine) : QImage();
    case V4L2_PIX_FMT_RGB24:
    case V4L2_PIX_FMT_BGR24:
        return accepts(width * 3, height)
                   ? QImage(data, width, height, bytesPerLine,
                            fourcc == V4L2_PIX_FMT_RGB24 ? QImage::Format_RGB888 : QImage::Format_BGR888)
                         .copy()
                   : QImage();
    case V4L2_PIX_FMT_GREY:
        return accepts(width, height) ? QImage(data, width, height, bytesPerLine, QImage::Format_Grayscale8).copy()
                                      : QImage();
    default:
        return {};
    }
}

} // namespace usk
