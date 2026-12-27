/// @file IsoExtractor.h
/// Copy of the files of an ISO to a FAT32 volume.
#pragma once

#include "core/common/ProcessRunner.h"
#include "core/storage/BlockIo.h"
#include "core/storage/BootConfigPatcher.h"

namespace usk {

/// Copies a directory tree to a FAT32 volume and adapts the boot menus.
class IsoExtractor
{
public:
    /// @param log receives the warnings for the user.
    IsoExtractor(const IProcessRunner& runner, BootConfigPatcher patcher, std::function<void(const Message&)> log);

    [[nodiscard]] Status copy(const QString& source, const QString& destination, const IoMonitor& monitor) const;

    /// Verifies without writing that the files can be copied to a partition of this size.
    [[nodiscard]] Status check(const QString& source, quint64 capacity) const;

    /// Installs GRUB for the computers without UEFI. The absence of GRUB is only a warning,
    /// because the drive still starts with UEFI.
    [[nodiscard]] Status installLegacyBoot(const QString& disk, const QString& mountPoint,
                                           const IoMonitor& monitor) const;

private:
    struct Item
    {
        QString source;
        QString relative;
        quint64 size{0};
    };
    [[nodiscard]] Result<QList<Item>> collect(const QString& source, quint64 available) const;
    [[nodiscard]] Status copyFile(const Item& item, const QString& target,
                                  const std::function<Status(quint64)>& advance) const;

    const IProcessRunner& m_runner;
    BootConfigPatcher m_patcher;
    std::function<void(const Message&)> m_log;
};

} // namespace usk
