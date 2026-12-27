#include "core/storage/SafetyGuard.h"

#include <algorithm>

namespace usk {

bool SafetyGuard::isUserMountPoint(const QString& path)
{
    return std::ranges::any_of(QStringList{"/media/", "/run/media/", "/mnt/", "/run/usb-swiss-knife/"},
                               [&path](const QString& prefix) { return path.startsWith(prefix); }) ||
           path == "/mnt";
}

QList<Message> SafetyGuard::blockers(const Drive& drive)
{
    QList<Message> reasons;
    if (!drive.isUsb()) {
        reasons << USK_TEXT("This drive is not connected by USB.");
    }
    if (drive.disk.type != "disk") {
        reasons << USK_TEXT("This is not a whole drive.");
    }
    if (drive.disk.readOnly) {
        reasons << USK_TEXT("The drive is write-protected.");
    }
    for (const auto& volume : drive.allVolumes()) {
        for (const auto& point : volume.mountPoints) {
            if (point == "[SWAP]") {
                reasons << Message(USK_TEXT("%1 is used as swap space."), {volume.path});
            } else if (!isUserMountPoint(point)) {
                reasons << Message(USK_TEXT("The system uses this drive: %1 is mounted on %2."), {volume.path, point});
            }
        }
        if (volume.type == "lvm" || volume.type.startsWith("raid") || volume.type == "mpath") {
            reasons << Message(USK_TEXT("%1 belongs to a volume group or to a RAID array."), {volume.path});
        }
    }
    return reasons;
}

Result<Drive> SafetyGuard::locate(const QList<Drive>& drives, const DeviceIdentity& expected, bool destructive)
{
    const auto found =
        std::ranges::find_if(drives, [&](const Drive& drive) { return drive.disk.path == expected.node; });
    if (found == drives.end()) {
        return fail(ErrorCode::NotFound, {USK_TEXT("The drive %1 is not connected any more."), {expected.node}});
    }
    if (found->identity != expected) {
        return fail(ErrorCode::Unsafe,
                    {USK_TEXT("%1 is not the drive that you selected. Nothing was done."), {expected.node}});
    }
    if (destructive) {
        if (const auto reasons = blockers(*found); !reasons.isEmpty()) {
            return fail(ErrorCode::Unsafe, reasons.first());
        }
    } else if (!found->isUsb()) {
        return fail(ErrorCode::Unsafe, USK_TEXT("This drive is not connected by USB."));
    }
    return *found;
}

} // namespace usk
