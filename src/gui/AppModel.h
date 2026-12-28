/// @file AppModel.h
/// State shared by the pages (Observer).
#pragma once

#include "core/common/ProcessRunner.h"
#include "core/media/AudioTypes.h"
#include "core/media/CameraTypes.h"
#include "core/security/SecurityAudit.h"
#include "core/storage/BlockInventory.h"
#include "core/usb/UsbInventory.h"

#include <QObject>
#include <QProcess>

#include <functional>

namespace usk {

/// Access to the computer. The tests replace each part by a fake.
struct Services
{
    const IProcessRunner& runner;
    const IUsbInventory& usb;
    const IBlockInventory& blocks;
    const ICameraProvider& cameras;
    AudioInventory audio{};
    QString historyFile{};       ///< Empty: the history is not saved.
    QStringList helperCommand{}; ///< Replaces pkexec in the tests.
    QStringList udevDirectories{"/etc/udev/rules.d"};
    /// Starts another graphical program and does not wait for its end.
    std::function<bool(const QString& program, const QStringList& arguments)> launch{
        [](const QString& program, const QStringList& arguments) {
            return QProcess::startDetached(program, arguments);
        }};
};

/// Current devices and drives. The pages read them again after changed().
class AppModel final : public QObject
{
    Q_OBJECT

public:
    explicit AppModel(const Services& services, QObject* parent = nullptr);

    [[nodiscard]] const Services& services() const { return m_services; }
    [[nodiscard]] const QList<UsbDevice>& devices() const { return m_devices; }
    [[nodiscard]] const QList<Drive>& drives() const { return m_drives; }
    [[nodiscard]] QList<Finding> findings() const;
    [[nodiscard]] DeviceHistory& history() { return m_history; }

    /// Reads the devices in the background. A call during a refresh starts another one after it.
    void refresh();

signals:
    void changed();
    void connected(const QString& name);

private:
    Services m_services;
    QList<UsbDevice> m_devices;
    QList<Drive> m_drives;
    QList<Finding> m_ruleFindings;
    DeviceHistory m_history;
    bool m_refreshing{false};
    bool m_again{false};
};

} // namespace usk
