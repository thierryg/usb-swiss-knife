#include "core/devices/DeviceReport.h"

namespace usk {

QString toPlainText(const DeviceReport& report)
{
    QString text;
    for (const auto& section : report) {
        text += section.title.localized() + '\n';
        for (const auto& row : section.rows) {
            text += "  " + row.name.localized() + ": " + row.value + '\n';
        }
    }
    return text;
}

QJsonObject toJson(const DeviceReport& report)
{
    QJsonObject object;
    for (const auto& section : report) {
        QJsonObject rows;
        for (const auto& row : section.rows) {
            rows[row.name.english()] = row.value;
        }
        object[section.title.english()] = rows;
    }
    return object;
}

} // namespace usk
