#include "core/storage/BlockInventory.h"

#include "core/common/FileSystem.h"
#include "core/usb/UsbTypes.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

namespace usk {
namespace {

quint64 toNumber(const QJsonValue& value)
{
    return value.isString() ? value.toString().toULongLong() : static_cast<quint64>(value.toDouble());
}

bool toBoolean(const QJsonValue& value)
{
    return value.isString() ? value.toString() == "1" : value.toBool();
}

Volume toVolume(const QJsonObject& object)
{
    Volume volume;
    volume.path = object["path"].toString();
    volume.kernelName = object["kname"].toString().section(u'/', -1);
    volume.type = object["type"].toString();
    volume.size = toNumber(object["size"]);
    volume.filesystem = object["fstype"].toString();
    volume.label = object["label"].toString();
    volume.uuid = object["uuid"].toString();
    volume.partitionType = object["parttypename"].toString();
    volume.used = toNumber(object["fsused"]);
    volume.readOnly = toBoolean(object["ro"]);
    for (const auto& point : object["mountpoints"].toArray()) {
        if (!point.toString().isEmpty()) { // lsblk prints null for a volume that is not mounted.
            volume.mountPoints << point.toString();
        }
    }
    for (const auto& child : object["children"].toArray()) {
        volume.children << toVolume(child.toObject());
    }
    return volume;
}

} // namespace

Result<QList<Drive>> IBlockInventory::usbDrives() const
{
    auto all = drives();
    if (all) {
        erase_if(*all, [](const Drive& drive) { return !drive.isUsb(); });
    }
    return all;
}

LsblkInventory::LsblkInventory(const IProcessRunner& runner, QString sysfsRoot)
    : m_runner(runner), m_sysfs(std::move(sysfsRoot))
{
}

Result<QList<Drive>> LsblkInventory::drives() const
{
    const auto output =
        m_runner.runChecked({"lsblk",
                             {"--json", "--bytes", "--output",
                              "NAME,PATH,KNAME,TYPE,SIZE,FSTYPE,LABEL,UUID,MOUNTPOINTS,RO,RM,TRAN,VENDOR,MODEL,SERIAL,"
                              "PTTYPE,PARTTYPENAME,FSUSED,LOG-SEC"}});
    return output ? parse(output->standardOutput) : std::unexpected(output.error());
}

Result<QList<Drive>> LsblkInventory::parse(const QByteArray& json) const
{
    const auto document = QJsonDocument::fromJson(json);
    if (!document["blockdevices"].isArray()) {
        return fail(ErrorCode::Format, USK_TEXT("The list of drives could not be read."));
    }
    QList<Drive> drives;
    for (const auto& value : document["blockdevices"].toArray()) {
        const auto object = value.toObject();
        if (object["type"].toString() != "disk" || toNumber(object["size"]) == 0) {
            continue; // Loop devices, optical drives and empty card readers.
        }
        Drive drive;
        drive.disk = toVolume(object);
        drive.vendor = object["vendor"].toString().trimmed();
        drive.model = object["model"].toString().trimmed();
        drive.transport = object["tran"].toString();
        drive.partitionTable = object["pttype"].toString();
        drive.removable = toBoolean(object["rm"]);
        drive.logicalSectorSize = std::max(512, static_cast<int>(toNumber(object["log-sec"])));
        drive.identity.node = drive.disk.path;
        drive.identity.serial = object["serial"].toString().trimmed();
        drive.identity.size = drive.disk.size;
        completeFromSysfs(drive);
        drives << drive;
    }
    return drives;
}

void LsblkInventory::completeFromSysfs(Drive& drive) const
{
    const QString base = m_sysfs + "/class/block/";
    const QString path = base + drive.disk.kernelName;
    drive.identity.diskSequence = readNumber(path + "/diskseq");
    for (auto& partition : drive.disk.children) {
        const auto directory = base + partition.kernelName;
        partition.number = static_cast<int>(readNumber(directory + "/partition"));
        partition.start = readNumber(directory + "/start") * 512; // Always in units of 512 bytes.
    }
    // .../usb3/3-2/3-2.1/3-2.1:1.0/host6/target6:0:0/6:0:0:0/block/sdb
    static const QRegularExpression pattern(R"(/(\d+-\d+(?:\.\d+)*)/\d+-[\d.]+:\d+\.\d+/)");
    const auto target = QFileInfo(path).canonicalFilePath();
    const auto match = pattern.match(target);
    if (match.hasMatch()) {
        drive.identity.usbId = match.captured(1);
        const auto usb = m_sysfs + "/bus/usb/devices/" + drive.identity.usbId;
        const auto vendor = readText(usb + "/idVendor");
        if (!vendor.isEmpty()) {
            drive.identity.vendorProduct = vendor + ':' + readText(usb + "/idProduct");
        }
        if (const auto serial = readText(usb + "/serial"); !serial.isEmpty()) {
            drive.identity.serial = serial; // lsblk sometimes returns the number of the bridge.
        }
    }
}

} // namespace usk
