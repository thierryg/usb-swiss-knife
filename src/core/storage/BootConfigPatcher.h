/// @file BootConfigPatcher.h
/// Adaptation of the boot menus of a live system that is copied on a USB drive.
#pragma once

#include <QByteArray>
#include <QString>

namespace usk {

/// Modifies the menus of GRUB and of Syslinux.
class BootConfigPatcher
{
public:
    struct Options
    {
        bool persistence{false};
        bool encryptedPersistence{false};
        QString oldLabel{}; ///< Volume label of the ISO.
        QString newLabel{}; ///< Label of the FAT32 partition.
    };

    explicit BootConfigPatcher(Options options) : m_options(std::move(options)) {}

    /// Returns the modified text. A text that needs no change is returned as is, and applying
    /// the function twice gives the same result as applying it once.
    [[nodiscard]] QByteArray patch(const QByteArray& text) const;

    /// True for the files that contain a boot menu.
    [[nodiscard]] static bool isBootConfig(const QString& relativePath);

private:
    [[nodiscard]] QByteArray patchLine(QByteArray line) const;

    Options m_options;
};

} // namespace usk
