/// @file VolumeManager.h
/// Everyday actions on the volumes, through the UDisks2 service.
#pragma once

#include "core/common/Result.h"
#include "core/common/Secret.h"
#include "core/storage/BlockTypes.h"

namespace usk {

/// Mounts, unmounts, unlocks and ejects (Facade over the D-Bus interface of UDisks2).
///
/// These actions do not need the helper: UDisks2 lets the active user do them.
class VolumeManager
{
public:
    /// Returns the mount point.
    [[nodiscard]] static Result<QString> mount(const QString& node);
    [[nodiscard]] static Status unmount(const QString& node);
    /// Returns the path of the opened volume.
    [[nodiscard]] static Result<QString> unlock(const QString& node, const Secret& passphrase);
    [[nodiscard]] static Status lock(const QString& node);
    /// Unmounts and locks every volume, then turns off the power of the port.
    [[nodiscard]] static Status eject(const Drive& drive);
};

} // namespace usk
