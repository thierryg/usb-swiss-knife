/// @file FileSystem.h
/// Small helpers to read the pseudo files of the kernel, and an owner for file descriptors.
#pragma once

#include "core/common/Result.h"

#include <QByteArray>
#include <QString>

#include <utility>

namespace usk {

/// Reads a small file. Returns an empty value when it does not exist or cannot be read, which
/// is normal in sysfs: a device can disappear at any time.
[[nodiscard]] QByteArray readBytes(const QString& path, qint64 limit = 1 << 20);
[[nodiscard]] QString readText(const QString& path);
[[nodiscard]] qulonglong readNumber(const QString& path, int base = 10, qulonglong fallback = 0);
/// Last component of the target of a symbolic link, or an empty string.
[[nodiscard]] QString linkName(const QString& path);

/// Writes a file atomically with private permissions, and creates its directory.
[[nodiscard]] Status writePrivateFile(const QString& path, const QByteArray& content);

/// Owner of a POSIX file descriptor.
class FileDescriptor
{
public:
    FileDescriptor() = default;
    explicit FileDescriptor(int descriptor) : m_descriptor(descriptor) {}
    FileDescriptor(FileDescriptor&& other) noexcept : m_descriptor(std::exchange(other.m_descriptor, -1)) {}
    FileDescriptor& operator=(FileDescriptor&& other) noexcept
    {
        std::swap(m_descriptor, other.m_descriptor);
        return *this;
    }
    FileDescriptor(const FileDescriptor&) = delete;
    FileDescriptor& operator=(const FileDescriptor&) = delete;
    ~FileDescriptor() { reset(); }

    [[nodiscard]] int get() const { return m_descriptor; }
    [[nodiscard]] bool isValid() const { return m_descriptor >= 0; }
    void reset();

private:
    int m_descriptor{-1};
};

} // namespace usk
