#include "core/forensics/ByteSource.h"

#include <QtEndian>

#include <algorithm>

namespace usk {
namespace {

constexpr qint64 CACHE = 1 << 20;

template <typename T> T readNumber(const IByteSource& source, quint64 offset, bool bigEndian)
{
    const auto bytes = source.read(offset, sizeof(T));
    if (bytes.size() != static_cast<qsizetype>(sizeof(T))) {
        return 0;
    }
    return bigEndian ? qFromBigEndian<T>(bytes.constData()) : qFromLittleEndian<T>(bytes.constData());
}

} // namespace

quint8 IByteSource::u8(quint64 offset) const
{
    return readNumber<quint8>(*this, offset, false);
}
quint16 IByteSource::u16le(quint64 offset) const
{
    return readNumber<quint16>(*this, offset, false);
}
quint32 IByteSource::u32le(quint64 offset) const
{
    return readNumber<quint32>(*this, offset, false);
}
quint64 IByteSource::u64le(quint64 offset) const
{
    return readNumber<quint64>(*this, offset, false);
}
quint16 IByteSource::u16be(quint64 offset) const
{
    return readNumber<quint16>(*this, offset, true);
}
quint32 IByteSource::u32be(quint64 offset) const
{
    return readNumber<quint32>(*this, offset, true);
}
quint64 IByteSource::u64be(quint64 offset) const
{
    return readNumber<quint64>(*this, offset, true);
}

std::optional<quint64> IByteSource::find(const QByteArray& sequence, quint64 from, quint64 limit) const
{
    limit = std::min(limit, size());
    const auto overlap = static_cast<quint64>(sequence.size() - 1);
    for (quint64 offset = from; offset < limit; offset += CACHE) {
        const auto wanted = std::min<quint64>(CACHE + overlap, limit - offset);
        const auto position = read(offset, static_cast<qint64>(wanted)).indexOf(sequence);
        if (position >= 0) {
            return offset + static_cast<quint64>(position);
        }
    }
    return std::nullopt;
}

QByteArray MemorySource::read(quint64 offset, qint64 length) const
{
    return offset >= size() ? QByteArray() : m_data.mid(static_cast<qsizetype>(offset), static_cast<qsizetype>(length));
}

Result<std::unique_ptr<FileSource>> FileSource::open(const QString& path)
{
    std::unique_ptr<FileSource> source(new FileSource);
    source->m_file.setFileName(path);
    if (!source->m_file.open(QIODevice::ReadOnly | QIODevice::Unbuffered)) {
        return fail(ErrorCode::Io, {USK_TEXT("Cannot open the file %1."), {path}}, source->m_file.errorString());
    }
    source->m_size = static_cast<quint64>(source->m_file.size());
    return source;
}

QByteArray FileSource::read(quint64 offset, qint64 length) const
{
    if (offset >= m_size || length <= 0) {
        return {};
    }
    length = static_cast<qint64>(std::min<quint64>(static_cast<quint64>(length), m_size - offset));
    if (length > CACHE) {
        m_file.seek(static_cast<qint64>(offset));
        return m_file.read(length);
    }
    const auto cached = static_cast<quint64>(m_cache.size());
    if (offset < m_cacheOffset || offset + static_cast<quint64>(length) > m_cacheOffset + cached) {
        m_file.seek(static_cast<qint64>(offset));
        m_cache = m_file.read(CACHE);
        m_cacheOffset = offset;
    }
    return m_cache.mid(static_cast<qsizetype>(offset - m_cacheOffset), static_cast<qsizetype>(length));
}

} // namespace usk
