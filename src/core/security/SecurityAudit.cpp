#include "core/security/SecurityAudit.h"

#include "core/common/FileSystem.h"

#include <QCryptographicHash>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

#include <algorithm>

namespace usk {
namespace {

constexpr int MAXIMUM_EVENTS = 5000;

/// The serial number is part of the key, so two identical drives have their own entries.
QString keyOf(const UsbDevice& device)
{
    return device.identifier() + '/' + device.serial;
}

QJsonObject toJson(const KnownDevice& device)
{
    return {{"identifier", device.identifier},
            {"serial", device.serial},
            {"name", device.name},
            {"functions", QJsonArray::fromStringList(device.functions)},
            {"fingerprint", device.fingerprint},
            {"firstSeen", device.firstSeen.toString(Qt::ISODate)},
            {"lastSeen", device.lastSeen.toString(Qt::ISODate)},
            {"connections", device.connections}};
}

bool hasInputFunction(const UsbDevice& device)
{
    return device.has(DeviceKind::Keyboard) || device.has(DeviceKind::Mouse);
}

} // namespace

QString fingerprintOf(const UsbDevice& device)
{
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(
        QString("%1|%2|%3").arg(device.identifier()).arg(device.deviceVersion).arg(device.deviceClass).toUtf8());
    for (const auto& interface : device.interfaces) {
        hash.addData(QString("|%1:%2:%3:%4")
                         .arg(interface.number)
                         .arg(interface.classCode)
                         .arg(interface.subclassCode)
                         .arg(interface.protocolCode)
                         .toUtf8());
    }
    return QString::fromLatin1(hash.result().toHex().left(32));
}

DeviceHistory::DeviceHistory(QString path) : m_path(std::move(path))
{
    load();
}

void DeviceHistory::load()
{
    const auto document = QJsonDocument::fromJson(readBytes(m_path, 64 << 20));
    for (const auto& value : document["devices"].toArray()) {
        const auto object = value.toObject();
        KnownDevice device;
        device.identifier = object["identifier"].toString();
        device.serial = object["serial"].toString();
        device.name = object["name"].toString();
        device.functions = object["functions"].toVariant().toStringList();
        device.fingerprint = object["fingerprint"].toString();
        device.firstSeen = QDateTime::fromString(object["firstSeen"].toString(), Qt::ISODate);
        device.lastSeen = QDateTime::fromString(object["lastSeen"].toString(), Qt::ISODate);
        device.connections = object["connections"].toInt();
        m_known[device.identifier + '/' + device.serial] = device;
    }
    for (const auto& value : document["events"].toArray()) {
        const auto object = value.toObject();
        m_events << ConnectionEvent{QDateTime::fromString(object["time"].toString(), Qt::ISODate),
                                    object["connected"].toBool(),
                                    object["port"].toString(),
                                    object["identifier"].toString(),
                                    object["name"].toString(),
                                    object["serial"].toString()};
    }
}

Status DeviceHistory::save() const
{
    QJsonArray devices;
    for (const auto& device : m_known) {
        devices << toJson(device);
    }
    QJsonArray events;
    for (const auto& event : m_events) {
        events << QJsonObject{
            {"time", event.time.toString(Qt::ISODate)}, {"connected", event.connected}, {"port", event.deviceId},
            {"identifier", event.identifier},           {"name", event.name},           {"serial", event.serial}};
    }
    return writePrivateFile(m_path, QJsonDocument(QJsonObject{{"devices", devices}, {"events", events}}).toJson());
}

Status DeviceHistory::clear()
{
    m_known.clear();
    m_events.clear();
    return save();
}

const KnownDevice* DeviceHistory::find(const UsbDevice& device) const
{
    const auto found = m_known.constFind(keyOf(device));
    return found == m_known.cend() ? nullptr : &*found;
}

QList<ConnectionEvent> DeviceHistory::update(const QList<UsbDevice>& devices, const QDateTime& now)
{
    QMap<QString, UsbDevice> present;
    for (const auto& device : devices) {
        if (!device.isRootHub()) {
            present[device.id + '/' + keyOf(device)] = device;
        }
    }
    QList<ConnectionEvent> added;
    const auto record = [&](const UsbDevice& device, bool connected) {
        added << ConnectionEvent{now, connected, device.id, device.identifier(), device.displayName(), device.serial};
    };
    for (auto it = present.cbegin(); it != present.cend(); ++it) {
        if (m_present.contains(it.key())) {
            continue;
        }
        auto& known = m_known[keyOf(*it)];
        if (known.identifier.isEmpty()) {
            known.identifier = it->identifier();
            known.serial = it->serial;
            known.firstSeen = now;
            known.fingerprint = fingerprintOf(*it); // The first one stays the reference.
            for (const auto function : it->functions) {
                known.functions << kindId(function);
            }
        }
        known.name = it->displayName();
        known.lastSeen = now;
        ++known.connections;
        if (!m_first) { // The devices present at startup did not just arrive.
            record(*it, true);
        }
    }
    for (auto it = m_present.cbegin(); it != m_present.cend(); ++it) {
        if (!present.contains(it.key())) {
            record(*it, false);
        }
    }
    m_first = false;
    m_present = present;
    m_events << added;
    if (m_events.size() > MAXIMUM_EVENTS) {
        m_events.remove(0, m_events.size() - MAXIMUM_EVENTS);
    }
    return added;
}

QList<Finding> auditDevices(const QList<UsbDevice>& devices, const DeviceHistory* history)
{
    QList<Finding> findings;
    QMap<QString, int> serials;
    for (const auto& device : devices) {
        if (device.isRootHub() || device.isHub()) {
            continue;
        }
        const auto add = [&](const char* id, Severity severity, Message message, Message advice) {
            findings << Finding{id, severity, device.id, std::move(message), std::move(advice)};
        };
        if (device.has(DeviceKind::Storage) && device.has(DeviceKind::Keyboard)) {
            add("hid.storage", Severity::Critical,
                USK_TEXT("This storage device is also a keyboard: it can type commands."),
                USK_TEXT("Disconnect it, unless it is a security product that you know."));
        } else if (device.has(DeviceKind::Serial) && device.has(DeviceKind::Keyboard)) {
            add("hid.serial", Severity::Warning,
                USK_TEXT("This keyboard also has a serial port, like the programmable attack devices."),
                USK_TEXT("Verify the origin of the device. Some programmable keyboards are legitimate."));
        } else if (device.has(DeviceKind::Network) && (hasInputFunction(device) || device.has(DeviceKind::Storage))) {
            add("network.composite", Severity::Warning,
                USK_TEXT("This device adds a network interface and other functions."),
                USK_TEXT("A malicious device can redirect the traffic. Telephones and modems do this "
                         "legitimately."));
        }
        if (device.has(DeviceKind::Storage) && device.serial.isEmpty()) {
            add("storage.serial", Severity::Info,
                USK_TEXT("The storage device has no serial number, so it cannot be recognized reliably."),
                USK_TEXT("This is frequent on low-cost drives. Test its real capacity."));
        }
        if (device.vendorId == 0 || device.vendorId == 0xffff) {
            add("identity.invalid", Severity::Warning,
                USK_TEXT("The device uses a vendor identifier that is not valid."),
                USK_TEXT("Verify the origin of the device."));
        }
        // The billboards built into the hubs of one model all have the same number.
        if (!device.serial.isEmpty() && device.kind != DeviceKind::Billboard && ++serials[keyOf(device)] == 2) {
            add("identity.duplicate", Severity::Warning,
                USK_TEXT("Two devices have the same identity and the same serial number."),
                USK_TEXT("One of them may be a copy."));
        }
        if (history != nullptr) {
            if (const auto* known = history->find(device);
                known != nullptr && known->fingerprint != fingerprintOf(device)) {
                add("identity.changed", Severity::Critical,
                    USK_TEXT("The functions of this device changed since its first connection."),
                    USK_TEXT("A firmware update can explain it. Otherwise, another device copies its "
                             "identity."));
            }
        }
    }
    return findings;
}

QList<Finding> auditUdevRules(const QStringList& directories)
{
    static const QRegularExpression open(R"(MODE\s*[:+]?=\s*"0?66[67]"|MODE\s*[:+]?=\s*"0?777")");
    QList<Finding> findings;
    for (const auto& directory : directories) {
        for (const auto& name : QDir(directory).entryList({"*.rules"}, QDir::Files)) {
            QStringList numbers;
            int number = 0;
            for (const auto& raw : readText(directory + '/' + name).split(u'\n')) {
                ++number;
                const auto line = raw.trimmed();
                if (!line.startsWith(u'#') && open.match(line).hasMatch()) {
                    numbers << QString::number(number);
                }
            }
            if (!numbers.isEmpty()) {
                findings << Finding{"udev.world",
                                    Severity::Warning,
                                    {},
                                    {USK_TEXT("The file %1 gives every user full access to some devices (lines %2)."),
                                     {directory + '/' + name, numbers.join(", ")}},
                                    USK_TEXT("Replace the mode with TAG+=\"uaccess\", which is limited to the active "
                                             "session.")};
            }
        }
    }
    return findings;
}

} // namespace usk
