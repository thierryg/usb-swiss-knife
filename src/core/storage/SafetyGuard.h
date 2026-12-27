/// @file SafetyGuard.h
/// Rules that protect the drives of the user against a mistake.
#pragma once

#include "core/common/Result.h"
#include "core/storage/BlockTypes.h"

namespace usk {

/// Decides whether a drive can be modified.
///
/// The interface calls it to explain a refusal early. The privileged helper calls it again, on
/// data that it read itself, before the first step and before each destructive step: only that
/// verification counts.
class SafetyGuard
{
public:
    /// Reasons that forbid any change. Empty when the drive can be modified.
    [[nodiscard]] static QList<Message> blockers(const Drive& drive);

    /// Finds the drive of a request and verifies that it is still the same one.
    /// @param destructive false for an operation that only reads.
    [[nodiscard]] static Result<Drive> locate(const QList<Drive>& drives, const DeviceIdentity& expected,
                                              bool destructive);

    /// True for a mount point that belongs to the user, and that can be released automatically.
    [[nodiscard]] static bool isUserMountPoint(const QString& path);
};

} // namespace usk
