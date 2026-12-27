#include "core/storage/ImageSource.h"

#include <archive.h>
#include <archive_entry.h>

#include <array>
#include <cerrno>
#include <cstring>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace usk {
namespace {

bool startsWith(const std::array<char, 8>& header, std::string_view magic)
{
    return std::memcmp(header.data(), magic.data(), magic.size()) == 0;
}

/// True for the containers that must be decoded. A raw image is read directly: libarchive
/// would take an ISO or a disk image that contains an archive for an archive.
bool isContainer(const std::array<char, 8>& header)
{
    using namespace std::string_view_literals;
    for (const auto magic : {"\x1f\x8b"sv, "BZh"sv,
                             "\xfd"
                             "7zXZ"sv,
                             "\x28\xb5\x2f\xfd"sv, "\x04\x22\x4d\x18"sv, "PK\x03\x04"sv}) {
        if (startsWith(header, magic)) {
            return true;
        }
    }
    return false;
}

} // namespace

void ImageSource::Closer::operator()(archive* handle) const
{
    ::archive_read_free(handle);
}

Result<ImageSource> ImageSource::open(FileDescriptor file)
{
    struct stat info
    {
    };
    if (::fstat(file.get(), &info) != 0) {
        return failErrno(USK_TEXT("The image cannot be read."));
    }
    // A pipe or a device could block the helper or reveal other data.
    if (!S_ISREG(info.st_mode)) {
        return fail(ErrorCode::InvalidArgument, USK_TEXT("The image is not a regular file."));
    }
    if (info.st_size == 0) {
        return fail(ErrorCode::Format, USK_TEXT("The image is empty."));
    }
    ImageSource source;
    source.m_file = std::move(file);
    source.m_fileSize = info.st_size;

    std::array<char, 8> header{};
    if (::pread(source.m_file.get(), header.data(), header.size(), 0) < 0) {
        return failErrno(USK_TEXT("The image cannot be read."));
    }
    ::lseek(source.m_file.get(), 0, SEEK_SET);
    if (!isContainer(header)) {
        ::posix_fadvise(source.m_file.get(), 0, 0, POSIX_FADV_SEQUENTIAL);
        return source;
    }

    source.m_compressed = true;
    source.m_archive.reset(::archive_read_new());
    auto* handle = source.m_archive.get();
    ::archive_read_support_filter_all(handle);
    ::archive_read_support_format_zip(handle);
    ::archive_read_support_format_raw(handle);
    archive_entry* entry = nullptr;
    int status = ::archive_read_open_fd(handle, source.m_file.get(), 1 << 20);
    // The first regular file of a ZIP archive is the image.
    while (status == ARCHIVE_OK && (status = ::archive_read_next_header(handle, &entry)) == ARCHIVE_OK) {
        const auto type = ::archive_entry_filetype(entry);
        if (type == AE_IFREG || type == 0) {
            break;
        }
    }
    if (status != ARCHIVE_OK) {
        return fail(ErrorCode::Format, USK_TEXT("The compressed image cannot be decoded."),
                    QString::fromUtf8(::archive_error_string(handle)));
    }
    return source;
}

Result<qint64> ImageSource::read(char* buffer, qint64 size)
{
    qint64 total = 0;
    while (total < size) {
        const auto wanted = static_cast<size_t>(size - total);
        const auto count = m_archive ? ::archive_read_data(m_archive.get(), buffer + total, wanted)
                                     : ::read(m_file.get(), buffer + total, wanted);
        if (count == 0) {
            break;
        }
        if (count < 0) {
            if (m_archive) {
                return fail(ErrorCode::Format, USK_TEXT("The compressed image cannot be decoded."),
                            QString::fromUtf8(::archive_error_string(m_archive.get())));
            }
            if (errno == EINTR) {
                continue;
            }
            return failErrno(USK_TEXT("The image cannot be read."));
        }
        total += count;
    }
    m_offset += total;
    return total;
}

qint64 ImageSource::position() const
{
    return m_archive ? ::archive_filter_bytes(m_archive.get(), -1) : m_offset;
}

} // namespace usk
