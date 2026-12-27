#include "core/usb/UsbIds.h"

#include <QFile>

namespace usk {

UsbIds UsbIds::loadSystem()
{
    for (const char* path :
         {"/var/lib/usbutils/usb.ids", "/usr/share/hwdata/usb.ids", "/usr/share/misc/usb.ids", "/usr/share/usb.ids"}) {
        if (auto ids = loadFile(path); !ids.isEmpty()) {
            return ids;
        }
    }
    return {};
}

UsbIds UsbIds::loadFile(const QString& path)
{
    UsbIds ids;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return ids;
    }
    quint16 vendor = 0;
    while (!file.atEnd()) {
        const auto line = file.readLine();
        if (line.startsWith('#') || line.trimmed().isEmpty()) {
            continue;
        }
        const bool isProduct = line.startsWith('\t');
        if (line.startsWith("\t\t")) {
            continue; // Interfaces.
        }
        const auto text = isProduct ? line.mid(1) : line;
        bool valid = false;
        const auto number = text.left(4).toUShort(&valid, 16);
        if (!valid || text.size() < 6 || text[4] != ' ') {
            break; // The lists of vendors ends where the lists of classes start.
        }
        const auto name = QString::fromUtf8(text.mid(4)).trimmed();
        if (isProduct) {
            ids.m_products.insert(static_cast<quint32>(vendor) << 16 | number, name);
        } else {
            vendor = number;
            ids.m_vendors.insert(vendor, name);
        }
    }
    return ids;
}

} // namespace usk
