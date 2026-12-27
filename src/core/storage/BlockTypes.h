/// @file BlockTypes.h
/// Drives, partitions and volumes.
#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace usk {

/// A block node: disk, partition, or volume stacked on a partition (LUKS, LVM, RAID).
struct Volume
{
    QString path; ///< "/dev/sdb1" or "/dev/mapper/name".
    QString kernelName{};
    QString type{}; ///< "disk", "part", "crypt", "lvm"...
    quint64 size{0};
    quint64 start{0}; ///< Offset in the disk, in bytes.
    int number{0};    ///< Partition number.
    QString filesystem{};
    QString label{};
    QString uuid{};
    QString partitionType{};
    quint64 used{0}; ///< Known for mounted volumes only.
    QStringList mountPoints{};
    bool readOnly{false};
    QList<Volume> children{};

    [[nodiscard]] bool isEncrypted() const { return filesystem == "crypto_LUKS" || filesystem == "BitLocker"; }
    [[nodiscard]] bool isMounted() const { return !mountPoints.isEmpty(); }
};

/// What identifies a physical drive. A node name such as /dev/sdb is not enough: the kernel
/// gives it to another drive after a reconnection.
struct DeviceIdentity
{
    QString node;            ///< "/dev/sdb", the location at the time of the selection.
    QString usbId{};         ///< Physical port, "3-2.1".
    QString vendorProduct{}; ///< "0951:1666"
    QString serial{};
    quint64 size{0};
    quint64 diskSequence{0}; ///< Counter of the kernel (5.15+), different for each connection.

    [[nodiscard]] QJsonObject toJson() const;
    [[nodiscard]] static DeviceIdentity fromJson(const QJsonObject& object);
    bool operator==(const DeviceIdentity&) const = default;
};

/// A physical drive with its partitions.
struct Drive
{
    Volume disk;
    QString vendor{};
    QString model{};
    QString transport{};      ///< "usb", "sata", "nvme"...
    QString partitionTable{}; ///< "gpt", "dos" or empty.
    bool removable{false};
    int logicalSectorSize{512};
    DeviceIdentity identity{};

    [[nodiscard]] QString displayName() const;
    [[nodiscard]] bool isUsb() const { return !identity.usbId.isEmpty(); }
    /// Every node of the drive, the disk first.
    [[nodiscard]] QList<Volume> allVolumes() const;
};

/// Path of a partition: "/dev/sdb" + 1 is "/dev/sdb1", "/dev/mmcblk0" + 1 is "/dev/mmcblk0p1".
[[nodiscard]] QString partitionPath(const QString& disk, int number);

} // namespace usk
