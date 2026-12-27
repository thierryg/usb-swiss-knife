/// @file ImageSource.h
/// Sequential reading of a disk image, compressed or not.
#pragma once

#include "core/common/FileSystem.h"
#include "core/common/Result.h"

#include <memory>

struct archive;

namespace usk {

/// Reads a raw image, an ISO, or an image compressed with gzip, bzip2, xz, zstd or lz4, or the
/// first file of a ZIP archive. libarchive detects the format from the content.
class ImageSource
{
public:
    /// Takes the ownership of an open file, whose access rights were already verified.
    [[nodiscard]] static Result<ImageSource> open(FileDescriptor file);

    /// Fills the buffer. The result is smaller than `size` only at the end of the image.
    [[nodiscard]] Result<qint64> read(char* buffer, qint64 size);

    /// Position in the file, for the progress bar, and its size.
    [[nodiscard]] qint64 position() const;
    [[nodiscard]] qint64 fileSize() const { return m_fileSize; }
    [[nodiscard]] bool isCompressed() const { return m_compressed; }

private:
    struct Closer
    {
        void operator()(archive* handle) const;
    };
    ImageSource() = default;

    FileDescriptor m_file;
    std::unique_ptr<archive, Closer> m_archive;
    qint64 m_fileSize{0};
    qint64 m_offset{0};
    bool m_compressed{false};
};

} // namespace usk
