/// @file ImageInspector.h
/// Identification of a disk image before it is written.
#pragma once

#include "core/common/Result.h"

#include <QString>
#include <QStringList>

namespace usk {

/// What the image contains, and how a USB drive can be made from it.
struct ImageInfo
{
    enum class Kind { Iso, DiskImage, Unknown };
    enum class Family { None, Debian, Ubuntu, Fedora, Arch, Windows, Other };

    QString path;
    Kind kind{Kind::Unknown};
    Family family{Family::None};
    bool compressed{false};
    quint64 fileSize{0};
    QString volumeLabel{};
    bool hybrid{false};     ///< Has a partition table: a byte copy starts from a USB drive.
    bool uefi{false};       ///< Contains a boot program for UEFI.
    bool legacyBoot{false}; ///< Contains an El Torito boot record.
    bool onlyUdf{false};    ///< The files are in UDF, as in the images of Windows.
    quint64 largestFile{0};
    QStringList notes{};

    [[nodiscard]] QString familyName() const;
    /// A byte copy gives a drive that starts.
    [[nodiscard]] bool canCopyBytes() const { return kind == Kind::DiskImage || hybrid; }
    /// The files can be copied on a FAT32 partition.
    [[nodiscard]] bool canExtract() const { return kind == Kind::Iso && !compressed; }
    [[nodiscard]] bool supportsPersistence() const
    {
        return canExtract() && (family == Family::Debian || family == Family::Ubuntu);
    }
    /// Label of the persistent volume that the system searches for.
    [[nodiscard]] QString persistenceLabel() const { return family == Family::Ubuntu ? "casper-rw" : "persistence"; }
};

/// Reads the headers and the list of files. Nothing is mounted and no privilege is needed.
[[nodiscard]] Result<ImageInfo> inspectImage(const QString& path);

} // namespace usk
