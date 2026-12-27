/// @file SecurityAudit.h
/// Search for suspicious devices.
#pragma once

#include "core/common/Result.h"
#include "core/usb/UsbDiagnostics.h"
#include "core/usb/UsbTypes.h"

#include <QDateTime>
#include <QJsonObject>
#include <QMap>

namespace usk {

/// What is remembered about a device between two connections.
struct KnownDevice
{
    QString identifier; ///< "046d:082d"
    QString serial{};
    QString name{};
    QStringList functions{};
    QString fingerprint{}; ///< Hash of the interfaces.
    QDateTime firstSeen{};
    QDateTime lastSeen{};
    int connections{0};
};

struct ConnectionEvent
{
    QDateTime time;
    bool connected{true};
    QString deviceId{};
    QString identifier{};
    QString name{};
    QString serial{};
};

/// Hash of what a device declares: its class, its interfaces and its firmware version.
[[nodiscard]] QString fingerprintOf(const UsbDevice& device);

/// Memory of the devices and of the connections (Repository), in a private JSON file.
class DeviceHistory
{
public:
    explicit DeviceHistory(QString path);

    /// Compares the list with the previous one and records the differences.
    QList<ConnectionEvent> update(const QList<UsbDevice>& devices, const QDateTime& now);

    [[nodiscard]] const QList<ConnectionEvent>& events() const { return m_events; }
    [[nodiscard]] const KnownDevice* find(const UsbDevice& device) const;
    [[nodiscard]] Status clear();
    [[nodiscard]] Status save() const;

private:
    void load();

    QString m_path;
    QMap<QString, KnownDevice> m_known;
    QList<ConnectionEvent> m_events;
    QMap<QString, UsbDevice> m_present;
    bool m_first{true};
};

/// Applies the security rules to the devices.
/// @param history optional: detects the devices whose functions changed.
[[nodiscard]] QList<Finding> auditDevices(const QList<UsbDevice>& devices, const DeviceHistory* history = nullptr);

/// Searches the udev rules that give everyone access to devices.
[[nodiscard]] QList<Finding> auditUdevRules(const QStringList& directories = {"/etc/udev/rules.d"});

} // namespace usk
