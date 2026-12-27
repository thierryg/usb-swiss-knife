/// @file DeviceReport.h
/// Information about a device, in a form that the interface, the command line and the reports
/// can all display.
#pragma once

#include "core/common/Message.h"

#include <QJsonObject>
#include <QList>

namespace usk {

struct ReportRow
{
    Message name;
    QString value;
};

struct ReportSection
{
    Message title;
    QList<ReportRow> rows{};

    /// Adds a row, except when the value is unknown.
    void add(const char* name, const QString& value)
    {
        if (!value.trimmed().isEmpty()) {
            rows << ReportRow{name, value.trimmed()};
        }
    }
};

using DeviceReport = QList<ReportSection>;

[[nodiscard]] QString toPlainText(const DeviceReport& report);
[[nodiscard]] QJsonObject toJson(const DeviceReport& report);

} // namespace usk
