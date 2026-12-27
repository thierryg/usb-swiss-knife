#include "core/usb/UsbMonitor.h"

#include <QSocketNotifier>

#include <libudev.h>

namespace usk {

UsbMonitor::UsbMonitor(QObject* parent) : QObject(parent), m_udev(::udev_new())
{
    m_timer.setSingleShot(true);
    m_timer.setInterval(400);
    connect(&m_timer, &QTimer::timeout, this, &UsbMonitor::changed);
    if (m_udev == nullptr) {
        return;
    }
    m_monitor = ::udev_monitor_new_from_netlink(m_udev, "udev");
    if (m_monitor == nullptr) {
        return;
    }
    for (const char* subsystem : {"usb", "block", "video4linux", "sound", "tty", "net"}) {
        ::udev_monitor_filter_add_match_subsystem_devtype(m_monitor, subsystem, nullptr);
    }
    if (::udev_monitor_enable_receiving(m_monitor) < 0) {
        ::udev_monitor_unref(m_monitor);
        m_monitor = nullptr;
        return;
    }
    auto* notifier = new QSocketNotifier(::udev_monitor_get_fd(m_monitor), QSocketNotifier::Read, this);
    connect(notifier, &QSocketNotifier::activated, this, &UsbMonitor::receive);
}

UsbMonitor::~UsbMonitor()
{
    if (m_monitor != nullptr) {
        ::udev_monitor_unref(m_monitor);
    }
    if (m_udev != nullptr) {
        ::udev_unref(m_udev);
    }
}

void UsbMonitor::receive()
{
    while (auto* device = ::udev_monitor_receive_device(m_monitor)) {
        ::udev_device_unref(device);
    }
    m_timer.start();
}

} // namespace usk
