/// @file ByteSource.h
/// Random access to evidence, always read-only.
#pragma once

#include "core/common/Result.h"

#include <QByteArray>
#include <QFile>

#include <memory>
#include <optional>

namespace usk {

/// Bytes to analyze: an image of a drive, a file or memory.
///
/// Reading after the end is not an error: it returns fewer bytes, or zeros for the numbers. The
/// parsers work on damaged data all the time, and they verify the sizes that they deduce.
class IByteSource
{
public:
    virtual ~IByteSource() = default;
    [[nodiscard]] virtual quint64 size() const = 0;
    [[nodiscard]] virtual QByteArray read(quint64 offset, qint64 length) const = 0;

    [[nodiscard]] quint8 u8(quint64 offset) const;
    [[nodiscard]] quint16 u16le(quint64 offset) const;
    [[nodiscard]] quint32 u32le(quint64 offset) const;
    [[nodiscard]] quint64 u64le(quint64 offset) const;
    [[nodiscard]] quint16 u16be(quint64 offset) const;
    [[nodiscard]] quint32 u32be(quint64 offset) const;
    [[nodiscard]] quint64 u64be(quint64 offset) const;
    [[nodiscard]] bool matches(quint64 offset, const QByteArray& expected) const
    {
        return read(offset, expected.size()) == expected;
    }
    /// Position of a sequence in [from, limit), or nothing.
    [[nodiscard]] std::optional<quint64> find(const QByteArray& sequence, quint64 from, quint64 limit) const;
};

class MemorySource final : public IByteSource
{
public:
    explicit MemorySource(QByteArray data) : m_data(std::move(data)) {}
    [[nodiscard]] quint64 size() const override { return static_cast<quint64>(m_data.size()); }
    [[nodiscard]] QByteArray read(quint64 offset, qint64 length) const override;

private:
    QByteArray m_data;
};

/// Reads a file through a cache of one block. Not safe for several threads.
class FileSource final : public IByteSource
{
public:
    [[nodiscard]] static Result<std::unique_ptr<FileSource>> open(const QString& path);
    [[nodiscard]] quint64 size() const override { return m_size; }
    [[nodiscard]] QByteArray read(quint64 offset, qint64 length) const override;

private:
    FileSource() = default;

    mutable QFile m_file;
    mutable QByteArray m_cache;
    mutable quint64 m_cacheOffset{0};
    quint64 m_size{0};
};

} // namespace usk
