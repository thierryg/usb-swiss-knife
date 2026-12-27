#include "core/storage/BlockTypes.h"

#include <functional>

namespace usk {

QJsonObject DeviceIdentity::toJson() const
{
    // 64-bit numbers do not fit in a JSON number, so they are strings.
    return {{"node", node},
            {"usbId", usbId},
            {"vendorProduct", vendorProduct},
            {"serial", serial},
            {"size", QString::number(size)},
            {"diskSequence", QString::number(diskSequence)}};
}

DeviceIdentity DeviceIdentity::fromJson(const QJsonObject& object)
{
    return {object["node"].toString(),
            object["usbId"].toString(),
            object["vendorProduct"].toString(),
            object["serial"].toString(),
            object["size"].toString().toULongLong(),
            object["diskSequence"].toString().toULongLong()};
}

QString Drive::displayName() const
{
    const auto name = (vendor + ' ' + model).simplified();
    return name.isEmpty() ? disk.path : name;
}

QList<Volume> Drive::allVolumes() const
{
    QList<Volume> volumes;
    const std::function<void(const Volume&)> visit = [&](const Volume& volume) {
        volumes << volume;
        for (const auto& child : volume.children) {
            visit(child);
        }
    };
    visit(disk);
    return volumes;
}

QString partitionPath(const QString& disk, int number)
{
    const bool endsWithDigit = !disk.isEmpty() && disk.back().isDigit();
    return disk + (endsWithDigit ? "p" : "") + QString::number(number);
}

} // namespace usk
