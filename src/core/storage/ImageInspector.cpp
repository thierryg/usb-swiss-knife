#include "core/storage/ImageInspector.h"

#include "core/storage/ImageSource.h"

#include <QFile>

#include <archive.h>
#include <archive_entry.h>

#include <algorithm>
#include <memory>

#include <fcntl.h>

namespace usk {
namespace {

constexpr qint64 SECTOR = 2048;
constexpr qint64 HEADER_SIZE = 32 * SECTOR;

void readFileList(const QString& path, ImageInfo& info)
{
    const std::unique_ptr<archive, void (*)(archive*)> handle(::archive_read_new(),
                                                              [](archive* a) { ::archive_read_free(a); });
    ::archive_read_support_format_iso9660(handle.get());
    if (::archive_read_open_filename(handle.get(), QFile::encodeName(path).constData(), 1 << 16) != ARCHIVE_OK) {
        return;
    }
    using Family = ImageInfo::Family;
    archive_entry* entry = nullptr;
    int count = 0;
    while (::archive_read_next_header(handle.get(), &entry) == ARCHIVE_OK && count < 200'000) {
        const char* name = ::archive_entry_pathname(entry);
        const auto file = QString::fromUtf8(name == nullptr ? "" : name).toLower();
        ++count;
        info.largestFile = std::max(info.largestFile, static_cast<quint64>(::archive_entry_size(entry)));
        if (file.startsWith("efi/boot/boot") && file.endsWith(".efi")) {
            info.uefi = true;
        }
        if (file == "casper" || file.startsWith("casper/")) {
            info.family = Family::Ubuntu;
        } else if (info.family != Family::Ubuntu && file.startsWith("live/") && file.endsWith(".squashfs")) {
            info.family = Family::Debian;
        } else if (info.family == Family::None && file.startsWith("liveos/")) {
            info.family = Family::Fedora;
        } else if (info.family == Family::None && file.startsWith("arch/")) {
            info.family = Family::Arch;
        } else if (file == "bootmgr" || file.startsWith("sources/install.")) {
            info.family = Family::Windows;
        }
    }
    // The image of Windows only shows a text file to the programs that do not support UDF.
    if (info.onlyUdf && count <= 3 && info.family == Family::None) {
        info.family = Family::Windows;
        info.uefi = true;
    } else if (count > 0 && info.family == Family::None) {
        info.family = Family::Other;
    }
}

} // namespace

QString ImageInfo::familyName() const
{
    switch (family) {
    case Family::Debian:
        return "Debian Live";
    case Family::Ubuntu:
        return "Ubuntu (casper)";
    case Family::Fedora:
        return "Fedora Live";
    case Family::Arch:
        return "Arch Linux";
    case Family::Windows:
        return "Windows";
    case Family::Other:
        return "ISO 9660";
    case Family::None:
        break;
    }
    return "–";
}

Result<ImageInfo> inspectImage(const QString& path)
{
    FileDescriptor file(::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC));
    if (!file.isValid()) {
        return failErrno({USK_TEXT("Cannot open the file %1."), {path}});
    }
    auto source = ImageSource::open(std::move(file));
    if (!source) {
        return std::unexpected(source.error());
    }
    QByteArray header(HEADER_SIZE, '\0');
    const auto size = source->read(header.data(), header.size());
    if (!size) {
        return std::unexpected(size.error());
    }

    ImageInfo info;
    info.path = path;
    info.compressed = source->isCompressed();
    info.fileSize = static_cast<quint64>(source->fileSize());
    const auto byte = [&header](qint64 offset) { return static_cast<quint8>(header[offset]); };
    // Signature of the MBR and at least one entry that is used.
    bool partitions = false;
    if (byte(510) == 0x55 && byte(511) == 0xaa) {
        for (int i = 0; i < 4; ++i) {
            partitions = partitions || byte(446 + i * 16 + 4) != 0;
        }
    }
    if (header.mid(16 * SECTOR + 1, 5) == "CD001") {
        info.kind = ImageInfo::Kind::Iso;
        info.hybrid = partitions;
        info.volumeLabel = QString::fromLatin1(header.mid(16 * SECTOR + 40, 32)).trimmed();
        for (qint64 sector = 17; sector < 32; ++sector) {
            const auto descriptor = header.mid(sector * SECTOR, 64);
            info.legacyBoot =
                info.legacyBoot || (descriptor.mid(1, 5) == "CD001" && descriptor.mid(7).startsWith("EL TORITO"));
            info.onlyUdf = info.onlyUdf || descriptor.mid(1, 5) == "NSR02" || descriptor.mid(1, 5) == "NSR03";
        }
        if (!info.compressed) {
            readFileList(path, info);
        }
    } else if (partitions) {
        info.kind = ImageInfo::Kind::DiskImage;
    }
    return info;
}

} // namespace usk
