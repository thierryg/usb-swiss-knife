/// @file UsbMonitor.h
/// Notification of the connections and the disconnections.
#pragma once

#include <QObject>
#include <QTimer>

struct udev;
struct udev_monitor;

namespace usk {

/// Observer of the events of udev. The events that arrive together are grouped, because one
/// device produces several of them: the device, its interfaces and its block devices.
class UsbMonitor final : public QObject
{
    Q_OBJECT

public:
    explicit UsbMonitor(QObject* parent = nullptr);
    ~UsbMonitor() override;

    [[nodiscard]] bool isActive() const { return m_monitor != nullptr; }

signals:
    /// The list of devices or of volumes changed.
    void changed();

private:
    void receive();

    udev* m_udev{nullptr};
    udev_monitor* m_monitor{nullptr};
    QTimer m_timer;
};

} // namespace usk
