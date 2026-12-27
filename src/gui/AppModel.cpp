#include "gui/AppModel.h"

#include "gui/Async.h"

#include <QSettings>

namespace usk {

AppModel::AppModel(const Services& services, QObject* parent)
    : QObject(parent), m_services(services), m_ruleFindings(auditUdevRules(services.udevDirectories)),
      m_history(services.historyFile)
{
}

QList<Finding> AppModel::findings() const
{
    return diagnoseTopology(m_devices) + auditDevices(m_devices, &m_history) + m_ruleFindings;
}

void AppModel::refresh()
{
    if (m_refreshing) {
        m_again = true;
        return;
    }
    m_refreshing = true;
    struct State
    {
        QList<UsbDevice> devices;
        QList<Drive> drives;
    };
    runAsync(
        this,
        [services = m_services] {
            return State{services.usb.devices(), services.blocks.usbDrives().value_or(QList<Drive>())};
        },
        [this](State state) {
            m_refreshing = false;
            m_devices = std::move(state.devices);
            m_drives = std::move(state.drives);
            if (QSettings().value("history", true).toBool()) {
                const auto events = m_history.update(m_devices, QDateTime::currentDateTime());
                for (const auto& event : events) {
                    if (event.connected) {
                        emit connected(event.name);
                    }
                }
                if (!m_services.historyFile.isEmpty()) {
                    if (const auto saved = m_history.save(); !saved) {
                        qWarning("%s", qUtf8Printable(saved.error().english()));
                    }
                }
            }
            emit changed();
            if (std::exchange(m_again, false)) {
                refresh();
            }
        });
}

} // namespace usk
