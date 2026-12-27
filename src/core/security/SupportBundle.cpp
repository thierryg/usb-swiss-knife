#include "core/security/SupportBundle.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSysInfo>

#include <algorithm>

namespace usk {

QString Anonymizer::aliasFor(const QString& value, const QString& category)
{
    auto& alias = m_aliases[value];
    if (alias.isEmpty()) {
        alias = QString("<%1-%2>").arg(category).arg(++m_counters[category]);
    }
    return alias;
}

void Anonymizer::addSecret(const QString& value, const QString& category)
{
    // A very short value, such as "0", would also replace unrelated text.
    if (value.trimmed().size() >= 4) {
        aliasFor(value, category);
    }
}

QString Anonymizer::apply(QString text)
{
    // The longest first: a value can contain another one.
    auto values = m_aliases.keys();
    std::ranges::sort(values, std::greater{}, &QString::size);
    for (const auto& value : std::as_const(values)) {
        text.replace(value, m_aliases[value], Qt::CaseInsensitive);
    }
    static const QRegularExpression mac(R"(\b(?:[0-9a-fA-F]{2}[:-]){5}[0-9a-fA-F]{2}\b)");
    static const QRegularExpression home(R"(/home/[^/\s"]+)");
    static const QRegularExpression media(R"(/media/(?!<)[^/\s"]+)");
    for (auto match = mac.match(text); match.hasMatch(); match = mac.match(text)) {
        text.replace(match.captured(), aliasFor(match.captured(), "mac"));
    }
    text.replace(home, "/home/<user>");
    text.replace(media, "/media/<user>");
    return text;
}

QList<Dependency> checkDependencies(const IProcessRunner& runner)
{
    QList<Dependency> list{
        {"lsblk", USK_TEXT("List of the drives")},
        {"sfdisk", USK_TEXT("Partitioning")},
        {"wipefs", USK_TEXT("Partitioning")},
        {"mkfs.vfat", USK_TEXT("FAT32 file system")},
        {"mkfs.exfat", USK_TEXT("exFAT file system")},
        {"mkfs.ntfs", USK_TEXT("NTFS file system")},
        {"mkfs.ext4", USK_TEXT("ext2, ext3 and ext4 file systems")},
        {"mkfs.btrfs", USK_TEXT("Btrfs file system")},
        {"mkfs.xfs", USK_TEXT("XFS file system")},
        {"mkfs.f2fs", USK_TEXT("F2FS file system")},
        {"mkudffs", USK_TEXT("UDF file system")},
        {"cryptsetup", USK_TEXT("Encryption")},
        {"pkexec", USK_TEXT("Authentication before a change")},
        {"grub-install", USK_TEXT("Live drives for BIOS computers")},
        {"wimlib-imagex", USK_TEXT("Installation drives for Windows")},
        {"sg_sanitize", USK_TEXT("Hardware erasure")},
        {"fls", USK_TEXT("Recovery of deleted files with their names")},
        {"gparted", USK_TEXT("Partition editor")},
        {"gnome-disks", USK_TEXT("Disk utility")},
        {"arecord", USK_TEXT("Test of the microphones")},
        {"aplay", USK_TEXT("Test of the loudspeakers")},
        {"lpstat", USK_TEXT("Printers")},
        {"scanimage", USK_TEXT("Scanners")},
        {"adb", USK_TEXT("Android devices")},
        {"ideviceinfo", USK_TEXT("Apple devices")},
        {"usbguard", USK_TEXT("Control of the authorized devices")},
        {"fwupdmgr", USK_TEXT("Firmware versions")},
    };
    for (auto& item : list) {
        item.path = runner.findExecutable(item.program);
        if (item.path.isEmpty() && item.program == "grub-install") {
            item.path = runner.findExecutable("grub2-install");
        }
    }
    return list;
}

QJsonObject toJson(const UsbDevice& device)
{
    QJsonArray interfaces;
    for (const auto& interface : device.interfaces) {
        interfaces << QJsonObject{{"number", interface.number},
                                  {"class", interface.className()},
                                  {"driver", interface.driver},
                                  {"supportedDrivers", QJsonArray::fromStringList(interface.supportedDrivers)}};
    }
    QStringList functions;
    for (const auto function : device.functions) {
        functions << kindId(function);
    }
    return {{"id", device.id},
            {"parent", device.parentId()},
            {"vendorId", hex4(device.vendorId)},
            {"productId", hex4(device.productId)},
            {"name", device.displayName()},
            {"manufacturer", device.manufacturer},
            {"serial", device.serial},
            {"type", kindId(device.kind)},
            {"functions", QJsonArray::fromStringList(functions)},
            {"speedMbps", device.speedMbps},
            {"maxPowerMilliamps", device.maxPowerMilliamps},
            {"authorized", device.authorized},
            {"drivers", QJsonArray::fromStringList(device.drivers())},
            {"interfaces", interfaces}};
}

QJsonObject toJson(const Drive& drive)
{
    QJsonArray volumes;
    for (const auto& volume : drive.allVolumes()) {
        volumes << QJsonObject{{"node", volume.path},
                               {"type", volume.type},
                               {"size", static_cast<double>(volume.size)},
                               {"filesystem", volume.filesystem},
                               {"label", volume.label},
                               {"mountPoints", QJsonArray::fromStringList(volume.mountPoints)}};
    }
    return {{"name", drive.displayName()},
            {"identity", drive.identity.toJson()},
            {"partitionTable", drive.partitionTable},
            {"volumes", volumes}};
}

QJsonObject toJson(const Finding& finding)
{
    return {{"id", finding.id},
            {"severity", severityId(finding.severity)},
            {"device", finding.deviceId},
            {"message", finding.message.english()},
            {"advice", finding.advice.english()}};
}

QString readKernelLog(const IProcessRunner& runner)
{
    auto output = runner.run({"journalctl", {"--dmesg", "--no-pager", "--output=short-monotonic", "--lines=5000"}});
    if (!output || !output->succeeded() || output->standardOutput.isEmpty()) {
        output = runner.run({"dmesg", {}});
    }
    if (!output) {
        return {};
    }
    static const QRegularExpression relevant(R"(\b(usb|xhci|ehci|uas|scsi|sd[a-z]|hid|uvcvideo|snd-usb|cdc)\b)",
                                             QRegularExpression::CaseInsensitiveOption);
    auto lines = output->text().split(u'\n').filter(relevant);
    return QStringList(lines.mid(std::max<qsizetype>(0, lines.size() - 500))).join(u'\n');
}

QByteArray createSupportBundle(const SupportData& data, bool anonymous)
{
    Anonymizer anonymizer;
    QJsonArray devices;
    for (const auto& device : data.devices) {
        anonymizer.addSecret(device.serial, "serial");
        devices << toJson(device);
    }
    QJsonArray drives;
    for (const auto& drive : data.drives) {
        anonymizer.addSecret(drive.identity.serial, "serial");
        for (const auto& volume : drive.allVolumes()) {
            anonymizer.addSecret(volume.uuid, "uuid");
            anonymizer.addSecret(volume.label, "label");
        }
        drives << toJson(drive);
    }
    QJsonArray findings;
    for (const auto& finding : data.findings) {
        findings << toJson(finding);
    }
    QJsonObject dependencies;
    for (const auto& dependency : data.dependencies) {
        dependencies[dependency.program] = dependency.path.isEmpty() ? QString("missing") : dependency.path;
    }
    anonymizer.addSecret(QSysInfo::machineHostName(), "host");
    const QJsonObject report{
        {"application", "USB Swiss Knife " USK_VERSION},
        {"anonymous", anonymous},
        {"system", QSysInfo::prettyProductName()},
        {"kernel", QSysInfo::kernelVersion()},
        {"devices", devices},
        {"drives", drives},
        {"findings", findings},
        {"dependencies", dependencies},
        {"kernelLog", QJsonArray::fromStringList(data.kernelLog.split(u'\n', Qt::SkipEmptyParts))}};
    const auto json = QJsonDocument(report).toJson();
    return anonymous ? anonymizer.apply(QString::fromUtf8(json)).toUtf8() : json;
}

} // namespace usk
