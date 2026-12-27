/// @file BlockInventory.h
/// List of the drives.
#pragma once

#include "core/common/ProcessRunner.h"
#include "core/storage/BlockTypes.h"

namespace usk {

/// Port that returns the drives of the computer.
class IBlockInventory
{
public:
    virtual ~IBlockInventory() = default;
    /// Every drive, including the internal ones. The interface only shows the USB drives, but
    /// the safety rules need the whole picture.
    [[nodiscard]] virtual Result<QList<Drive>> drives() const = 0;

    [[nodiscard]] Result<QList<Drive>> usbDrives() const;
};

/// Adapter of lsblk, completed with sysfs.
class LsblkInventory final : public IBlockInventory
{
public:
    explicit LsblkInventory(const IProcessRunner& runner, QString sysfsRoot = "/sys");

    [[nodiscard]] Result<QList<Drive>> drives() const override;

    /// Parses the JSON output of lsblk. Public for the tests.
    [[nodiscard]] Result<QList<Drive>> parse(const QByteArray& json) const;

private:
    void completeFromSysfs(Drive& drive) const;

    const IProcessRunner& m_runner;
    QString m_sysfs;
};

} // namespace usk
